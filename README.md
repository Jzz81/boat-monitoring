# boat-monitoring

Firmware for an ESP32-based monitor on an unoccupied boat: it logs cabin and
outside climate plus battery state, stores the measurements locally, and
uploads them to InfluxDB whenever a network is reachable.

The design assumption is that the boat is usually empty, the power budget is
tight, and the network is unreliable. Measurements are therefore always
written to flash first and uploaded opportunistically — a missed upload costs
nothing, and nothing is deleted before it has been sent.

## Hardware

| Part | Detail |
|---|---|
| Board | Seeed XIAO ESP32C3 |
| Climate sensors | 2 × SHT31 over I²C — `0x44` inside, `0x45` outside |
| Battery | JK B2A8S20P-HC BMS over UART, 115200 baud |
| Main switch | 12 V detection through an optocoupler on D2 (GPIO 4) |

### Pinout

```
                                                                  |-GND VOEDING
                                                                  |-GND OPTOCOUPLER
                             _____________                        |-GND UART COMM (BMS)
                         D0  |           |  5V  -RED-VOEDING 5V   |-GND SENSORS (SHT31)
                         D1  |  SEEED    |  GND -BLACK------------|
OPTOCOUPLER OUT-ORANGE-  D2  |  XIAO     |  3V3 -YELLOW------|
                         D3  |  ESP32C3  |  D10              |-SUPPLY SENSORS
SENSORS SDA -----BLUE--  D4  |           |  D9               |-SUPPLY OPTOCOUPLER
SENSORS SCL -----WHITE-  D5  |           |  D8
UART TX (BMS) ---GREEN-  D6  |___________|  D7 -YELLOW- UART RX (BMS)
```

JK BMS UART-TTL socket (4-pin, JST 1.25 mm):

```
┌─── ─────── ────┐
│ O   O   O   O  │
│GND  RX  TX VBAT│
└────────────────┘
  │   │   │
  │   │   └─── D7 (rx_pin) (yellow)
  │   └─────── D6 (tx_pin) (green)
  └─────────── GND (black)
```

Note that VBAT on the BMS socket is **not** connected; the board is powered
separately.

## How it works

The main switch decides the mode. The optocoupler is read at boot and
continuously in the main loop, so flipping the switch takes effect
immediately.

### OFFLINE — main switch off

The boat is unoccupied and power matters.

1. Wake from deep sleep (timer or the main switch going on).
2. Take one measurement, store it.
3. Every 6th measurement the RTC buffer is flushed to flash, WiFi is brought
   up, time is synced and the backlog is uploaded.
4. Deep sleep again.

With the default 600 s interval that is one measurement every 10 minutes and
one upload per hour.

### ONLINE — main switch on

Someone is aboard, mains or engine charging is available.

- A measurement every 2 seconds (`DASHBOARD_INTERVAL_MS`) feeds the web
  dashboard.
- Those samples are **averaged** over the storage interval and written away as
  a single data point, so the stored series has the same resolution in both
  modes.
- The web interface is served over the boat's WiFi, or over a fallback access
  point if no network is reachable.
- No deep sleep.

Averaging rather than sub-sampling matters for the BMS flags: the status and
warning bits are OR-ed across the window, so a balancer cycle or a brief
overcurrent that lasts a few seconds still shows up in the stored point.

## Data storage

Measurements go into an RTC-memory ring of 6 points first, which survives deep
sleep. When it is full the whole buffer is appended to `/measurements.bin` on
LittleFS and an upload is attempted.

### File format

```
[MeasurementsHeader][DataPoint][DataPoint]...
```

The 8-byte header carries a magic value (`BOAT`), a format version and the
record size. On boot the file is validated:

| Situation | Action |
|---|---|
| No file | Header written on the first measurement |
| Magic and version match | Used; file is truncated if it ends mid-record |
| No magic (pre-versioning file) | Migrated in place, measurements kept |
| Unknown version or record size | **File is deleted** — see below |

A record is a raw dump of the `DataPoint` struct (64 bytes in version 2). The
device cannot read an older layout and there is no way to download the file,
so an unreadable file is removed rather than kept as a backup that only
consumes space and skews the purge threshold.

> **Before flashing firmware that changes the storage format, use *Upload now*
> on the Connections page.** Anything still queued is lost otherwise.

### Purging

`purgeOldData()` runs after every flush. A record may be removed when it is:

- **2 weeks old and uploaded**, or
- **4 weeks old and storage is above 50 %** (keeps flash wear down while there
  is room to spare), or
- **6 weeks old**, unconditionally.

Records with a timestamp from before the first time sync are removed too; they
are rejected by the upload path anyway. Records with a timestamp in the future
are kept, because their age cannot be established.

The file can only be rewritten as a whole, so the purge waits until at least
144 records are eligible (about one rewrite per day at a 600 s interval).
Without that threshold the whole file would be rewritten every hour for a
handful of expired records.

Nothing is purged while the clock is unsynced.

### Clock drift correction

The XIAO has no 32.768 kHz crystal, so deep-sleep timekeeping runs on the
internal RC oscillator (`CONFIG_ESP32C3_RTC_CLK_SRC_INT_RC`). Over a week
without a sync that is worth minutes to tens of minutes, which is material
against 10-minute data points.

At each successful NTP sync the firmware compares what the drifted clock read
against the real time and rescales the timestamps of everything recorded since
the previous sync:

```
corrected = anchor + (measured − anchor) × (real elapsed / measured elapsed)
```

The previous sync is an exact anchor, because the clock was set to the true
time at that moment. Both the flash records and the RTC buffer are corrected.
Records from an earlier sync period are left alone, and an implausible
correction factor (outside 0.5–2.0) is refused.

The measured drift is logged in ppm at every sync, so the real figure for a
given board can simply be read from the log.

## Upload

Line protocol to the InfluxDB v2 write API, in batches of up to 24 records,
with Cloudflare Access headers if configured. Measurement name `boat`, tagged
with `device`.

Fields: `temperature_inside`, `humidity_inside`, `dewpoint_inside`,
`abs_humidity_inside` and the same four for `_outside`; `battery_voltage`,
`battery_soc`; `bms_status_bits`, `bms_warning_bits` plus the decoded
`alarm_*`, `chg_mos_on`, `dis_mos_on` and `balancing` flags.

Dew point and absolute humidity are derived on the device from temperature and
relative humidity (Magnus formula, Sonntag coefficients). A field whose value
is NaN is omitted from the line rather than sent as zero, so a failed sensor
leaves a gap in the series instead of a plausible-looking lie.

Records are only marked as uploaded after the server confirms the write.

## Web interface

Served on port 80 whenever the device is in ONLINE mode.

| Path | Purpose |
|---|---|
| `/` | Dashboard: battery, inside and outside climate, system and WiFi status |
| `/settings` | All configuration, with a "show passwords" toggle |
| `/connections` | Connection tests and manual upload |
| `/log` | System log viewer, newest first, filterable to warnings and errors |

The Connections page can test the online WiFi, the offline WiFi and the
InfluxDB route without waiting for the next scheduled upload. A WiFi test
necessarily drops the connection it is being operated over — the page keeps
polling and recovers by itself, and the original connection is restored
afterwards. The InfluxDB test writes one point to the measurement
`boat_selftest`, using the real upload path, so token, org, bucket and
Cloudflare headers are all exercised.

*Upload now* drains the whole queue in batches instead of the usual one batch
per flush.

### Fallback access point

If no WiFi is reachable for 60 seconds, the device opens an open access point
`Boat-Monitor-Setup` on `192.168.5.1` and serves the WiFi setup page. It keeps
trying the configured network in the background, so the AP disappears again by
itself once the network returns. Entering new credentials starts a
non-blocking attempt and the page reports the new IP address before the AP
shuts down.

## Configuration

Settings live in `/settings.json` on the LittleFS partition and are editable
through the web interface. `data/settings.json` is gitignored; copy
`data/settings.example.json` and upload it with:

```
pio run --target uploadfs
```

| Key | Meaning |
|---|---|
| `device_name` | InfluxDB `device` tag |
| `offline_wifi_ssid` / `_password` | Network used in OFFLINE mode |
| `online_wifi_ssid` / `_password` | Network used in ONLINE mode |
| `influx_server` / `_org` / `_bucket` / `_token` | InfluxDB v2 target |
| `cloudflare_client_id` / `_secret` | Optional Cloudflare Access service token |
| `offline_measurement_interval_seconds` | Storage interval, used in **both** modes |
| `online_measurement_interval_seconds` | Currently unused — see Known issues |

## Building

```
pio run                      # build
pio run --target upload      # flash
pio run --target uploadfs    # upload the data/ directory to LittleFS
pio device monitor           # serial log
```

The LittleFS partition is 1408 KB. At a 600 s storage interval the
measurements file grows by about 9 KB per day, so the 2-week retention is
roughly 126 KB.

## Source layout

| File | Responsibility |
|---|---|
| `main.cpp` | Mode selection, main loop, network policy |
| `measurement.cpp` | Taking samples and averaging them over a window |
| `sensors.cpp` | SHT31 I²C, dew point and absolute humidity |
| `bms.cpp` | JK BMS UART protocol, frame parsing, flag decoding |
| `storage.cpp` | RTC buffer, `measurements.bin`, purging, drift correction |
| `clock.cpp` | NTP sync and drift measurement |
| `network.cpp` | WiFi station, non-blocking connect, fallback AP |
| `influxdb.cpp` | Line protocol and the write request |
| `webserver.cpp` | All HTTP endpoints and pages |
| `diagnostics.cpp` | Manual connection tests and forced upload |
| `output.cpp` | Logging to serial, `/log.txt` and `/problems.txt` |
| `config.cpp` | Reading and writing `settings.json` |
| `sleep.cpp` | Deep sleep and wake-up sources |

Failures from the sensors and the BMS are logged **only on a state change**,
including the first reading after boot. The BMS is read every 2 seconds in
ONLINE mode, so logging each failure would write 1800 lines an hour to flash.
A change of cause — say from "no start bytes" to "checksum mismatch" — counts
as a change and is reported.

## Known issues

`CODEREVIEW.md` holds a full review of the codebase. The main items still
open:

- `online_measurement_interval_seconds` is no longer read; the storage
  interval comes from the offline setting in both modes. The field should be
  removed or the pair renamed to `storage_interval_seconds`.
- `time_valid` and `seconds_since_sync` in `DataPoint` have no consumer. They
  predate the drift correction and can go at the next format version.
- Configuration values are inserted into HTML without escaping, and the web
  interface has no authentication at all.
- `uploadDataPoints()` finds the contiguous tail of unsent records. A record
  stranded before an already-uploaded one is skipped by the hourly upload;
  *Upload now* scans the whole file and does pick it up.
- `syncTime()` and the upload block the main loop for up to 20 seconds, once
  per flush.

## Version history

| Version | Contents |
|---|---|
| v0.4 | Averaging in ONLINE mode, versioned storage format, purge rules, clock drift correction, dew point and absolute humidity, non-blocking WiFi with fallback AP, connection tests, forced upload, rebuilt dashboard |
| v0.3 | Raw BMS parser and web-based log viewer |
| v0.2 | Web settings management, batch uploads |
| v0.1 | Sensor monitoring, WiFi, InfluxDB upload |
