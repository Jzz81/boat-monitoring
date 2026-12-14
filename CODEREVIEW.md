# Code review `/src`

Review van alle 21 bestanden in `src/`, gericht op bugs en fouten.
Gesorteerd op ernst. Regelnummers verwijzen naar de staat bij commit `a2aff35`.

---

## 1. Kritiek

### 1.1 `#include "settings.h"` pakt een ESP-BLE-Mesh header
`src/config.h:4`

Er bestaat geen `settings.h` in dit project. De build slaagt toch, omdat de
include-zoekpaden van het Arduino-framework
`.../tools/sdk/esp32c3/include/bt/esp_ble_mesh/mesh_core/` bevatten — en dáár
staat een `settings.h`. Je trekt dus een interne BLE-mesh header je config in.

Geverifieerd: dat pad staat in `.pio/build/seeed_xiao_esp32c3/idedata.json`.

> Let op: datzelfde pad bevat ook een map `storage/`. Een toekomstige
> `#include <storage.h>` (punthaken) zou net zo stilzwijgend verkeerd kunnen
> resolven. Gebruik consequent quotes voor eigen headers.

**Fix:** de include weghalen.

---

### 1.2 ID-teller: duplicaten en reset na deep sleep
`src/main.cpp:14`, `src/main.cpp:22`, `src/main.cpp:88-91`, `src/storage.cpp:24-63`

Drie problemen in één mechanisme:

1. **Off-by-one.** `lastStoredId()` geeft de *laatst gebruikte* id terug.
   `data.id = id++` (`main.cpp:22`) gebruikt die waarde opnieuw voor het eerste
   nieuwe punt. Het laatste punt in flash en het eerste nieuwe punt krijgen
   dezelfde id. Moet `++id` zijn (of `id = last + 1`).

2. **RTC-fallback wordt overgeslagen bij een lege/ontbrekende flash.** De check
   op `rtcBuffer[rtcCount-1].id` (`storage.cpp:51-59`) staat *alleen* in het
   succespad. Bestaat `/measurements.bin` nog niet (de eerste 6 metingen), dan
   geeft `lastStoredId()` `false` en zet `main.cpp:90` `id = 0` — terwijl er wél
   datapunten in RTC-geheugen staan. Gevolg: de eerste 6 metingen in OFFLINE
   mode krijgen allemaal id 0, want `id` zelf is geen `RTC_DATA_ATTR` en gaat
   bij elke deep sleep verloren.

3. **`size_t` underflow bij een leeg bestand.** `storage.cpp:33`:
   `file.size() - DATA_POINT_SIZE` wrapt naar ~2^32 als het bestand 0 bytes is.
   Je wordt nu gered doordat de daaropvolgende `seek`/`read` faalt, maar dat is
   toeval. Guard op `file.size() < DATA_POINT_SIZE` toevoegen.

**Fix-richting:** maak `id` een `RTC_DATA_ATTR`, verplaats de RTC-check naar
buiten het succespad, en gebruik `++id`.

---

### 1.3 Flash loopt vol en slijt in ONLINE mode
`src/main.cpp:131-136`, `src/storage.cpp:290-295`, `src/storage.cpp:65-79`

In ONLINE mode wordt *elke* meting (default elke 2 s, `config.cpp:76`) naar
flash weggeschreven. Dat is 1800 datapunten/uur × 48 bytes ≈ **86 KB per uur**,
plus logregels. Een LittleFS-partitie van ~1,4 MB is in ongeveer een halve dag
vol. `purgeOldData()` (`storage.cpp:290`) is een lege stub die altijd `true`
teruggeeft, dus er wordt nooit iets opgeruimd.

De README beschrijft bovendien iets anders: "Still keep storing 10 minute data
points" in ONLINE mode. De implementatie slaat alles op in dezelfde resolutie
als de live-meting.

**Fix-richting:** scheid de meetfrequentie van de opslagfrequentie — meet snel
voor het dashboard, maar sla alleen elke N seconden een punt op. En implementeer
`purgeOldData()` (staat al op je TODO).

---

### 1.4 Dataverlies bij mislukte flush, zonder dat je het merkt
`src/storage.cpp:65-79`, `src/storage.cpp:81-91`, `src/storage.cpp:93-110`

`storeDataPoint()` roept `writeRTCBufferToFlash()` aan en zet daarna
onvoorwaardelijk `rtcCount = 0`. De returnwaarde wordt genegeerd.
`writeRTCBufferToFlash()` negeert op zijn beurt de returnwaarde van
`writeDataToFlash()` en geeft altijd hard `return true` terug.

Een volle of kapotte filesystem leidt dus tot stille verliezen van 6 metingen
per keer, zonder waarschuwing in het log.

Daarnaast: `storage.cpp:67` en `:84` hardcoden `6` terwijl
`RTC_BUFFER_SIZE` (`storage.h:32`) bestaat. Ook de definitie op `storage.cpp:10`
gebruikt `[6]` in plaats van de constante. Als iemand `RTC_BUFFER_SIZE`
verhoogt, loopt `storeDataPoint()` het array uit (`rtcCount == 6` wordt nooit
meer waar bij een groter buffer? nee — erger: de flush gebeurt te vroeg en
`writeRTCBufferToFlash` schrijft maar 6 van de N punten weg).

Kleinigheid: `storage.cpp:109` is onbereikbare dode code (`return true;` na
`return written == DATA_POINT_SIZE;`).

---

### 1.5 Niet-geüploade records kunnen permanent gestrand raken
`src/storage.cpp:170-225`, `src/influxdb.cpp:40-83`

`findUploadDatapointFilePosition()` scant **achterwaarts** en stopt bij de eerste
record met `uploaded == true`. Het gaat er dus van uit dat alle niet-geüploade
records één aaneengesloten blok aan het eind van het bestand vormen.

Die aanname breekt in `uploadDataPoints()`: records met een ongeldige timestamp
worden *direct* als uploaded gemarkeerd (`influxdb.cpp:54`), nog vóór de
HTTP-POST. Mislukt die POST daarna (`influxdb.cpp:76-77` — vroege return), dan
staat er nu een `uploaded == true` record middenin het blok. Bij de volgende
ronde stopt de achterwaartse scan daar, en alles dáárvóór wordt nooit meer
geüpload.

**Fix-richting:** markeer ongeldige timestamps pas op hetzelfde moment als de
succesvolle records, of gebruik een aparte vlag/voorwaartse scan.

Ook relevant: die achterwaartse scan doet één `seek` + `read` van 48 bytes per
record, vanaf het einde. Bij een bestand van 1 MB zijn dat ~20.000 losse reads
per upload-poging.

`findNonValidTimeDataPointFilePosition()` (`storage.cpp:112-168`) is een bijna
letterlijke kopie van dezelfde functie en wordt nergens aangeroepen.

---

### 1.6 BMS wordt nooit geïnitialiseerd in OFFLINE mode
`src/main.cpp:93-112`, `src/bms.cpp:139-144`

`BMS_comms_init()` staat alleen in de ONLINE-tak (`main.cpp:98`). In OFFLINE
mode wordt `sensorReading()` → `readBMSData()` → `readBmsFrame()` aangeroepen op
een `HardwareSerial` waarop nooit `begin()` is gedaan. Resultaat: elke meting
loopt 1 s in de timeout (`BMS_TIMEOUT_MS`), schrijft een warning naar flash, en
levert nul batterijdata — precies de data die je op de boot het hardst nodig
hebt.

---

### 1.7 `syncTime()` liegt als de klok al gezet is
`src/clock.cpp:8-34`

`getLocalTime()` geeft `true` terug zodra de systeemtijd *plausibel* is — niet
pas als NTP geantwoord heeft. Na een eerdere sync blijft de tijd in RTC staan
over deep sleep heen, dus de eerste iteratie van de lus slaagt onmiddellijk,
ook als er helemaal geen WiFi/NTP is.

Gevolgen: `lastTimeSync` (`clock.cpp:22`) wordt op de *ongesynchroniseerde* tijd
gezet, `seconds_since_sync` wordt betekenisloos, en `main.cpp:45/54` concludeert
ten onrechte dat uploaden veilig is.

**Fix-richting:** noteer `time(nullptr)` vóór `configTime()` en wacht tot de
waarde daadwerkelijk verspringt, of gebruik
`sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED`.

Verder in dit bestand:
- `getUnixTime()` (`clock.cpp:36`) en `getTimestamp()` (`clock.cpp:53`) zijn
  identiek; `getUnixTime()` wordt nergens gebruikt.
- `TIME_VALID_PERIOD` (`clock.h:6`) wordt nergens gebruikt — `isTimeValid()`
  (`clock.cpp:44`) controleert alleen of de tijd na 2020 ligt, niet hoe oud de
  laatste sync is. Dat is waarschijnlijk niet wat je bedoelde.
- `readTime()` (`clock.cpp:64`): als `lastTimeSync == 0` wordt
  `seconds_since_sync` gelijk aan de volledige unix-timestamp.

---

## 2. Belangrijk

### 2.1 `handleData()` produceert ongeldige JSON bij NaN
`src/webserver.cpp:354-391`

`String(NAN, 1)` levert `"nan"` op. Faalt de SHT31, dan verstuur je
`{"temperature_inside":nan, ...}`. Dat is geen geldige JSON, dus `response.json()`
in de browser gooit, de `catch` vangt het op (`webserver.cpp:103`) en het hele
dashboard blijft op `--` staan — ook de velden die wél goed zijn.

**Fix-richting:** `isnan()` checken en `null` schrijven, en in de JS `?? '--'`
gebruiken.

### 2.2 Nul-waarden worden als echte metingen geüpload
`src/main.cpp:21`, `src/sensors.cpp:24-33`, `src/influxdb.cpp:132-139`

`DataPoint data = DataPoint();` nulinitialiseert alles. Er is maar één SHT31
aangesloten (`sensors.cpp:9`), dus `temperature_outside` en `humidity_outside`
blijven `0.0` — en `addFloat()` filtert alleen NaN/inf weg, niet 0. Je database
krijgt dus een constante buitentemperatuur van 0,00 °C.

Hetzelfde geldt voor `battery_voltage`/`battery_soc` als `readBMSData()` faalt
(zie 1.6): dan upload je 0 V en 0 % SOC als echte meetwaarden. Dat is erger dan
een gat in de grafiek — het lijkt op een lege accu.

**Fix-richting:** initialiseer de float-velden op `NAN` in plaats van 0.

### 2.3 `handleSaveSettings()` valideert niets
`src/webserver.cpp:584-637`

- Ontbrekende form-velden geven `server.arg()` een lege string terug. Eén
  onvolledige POST wist dus je WiFi-wachtwoord, Influx-token en Cloudflare
  secret. Gebruik `server.hasArg()` en laat ontbrekende velden ongemoeid.
- `.toInt()` geeft `0` bij een lege of niet-numerieke waarde
  (`webserver.cpp:620`, `:623`). `online_measurement_interval_seconds = 0` maakt
  van de loop een continue meetlus (`main.cpp:131`): BMS uitlezen, naar flash
  schrijven en loggen zo snel als de CPU kan.
- Waarden > 65535 wrappen stil in de `uint16_t` velden.
- De `min='1'` in het HTML-formulier (`webserver.cpp:563`) is client-side en
  biedt geen enkele bescherming.

### 2.4 Geen HTML-escaping van configuratiewaarden
`src/webserver.cpp:136`, `:219`, `:231`, `:249`, `:483-552`

Alle config-strings worden rechtstreeks in HTML gezet, waarvan een groot deel
binnen single-quoted attributen (`value='...'`). Een SSID of wachtwoord met een
`'` erin breekt het formulier; een `<script>` in `device_name` wordt uitgevoerd.
Er zit bovendien geen enkele authenticatie op `/settings`, en het
Influx-token en de wachtwoorden staan in plain text in de paginabron (ook bij
`type='password'`).

Voor een netwerk aan boord misschien acceptabel, maar wees je ervan bewust —
zeker als je later een AP-mode toevoegt (staat op je TODO).

### 2.5 `String(WiFi.localIP())` logt een decimaal getal
`src/network.cpp:71`

`IPAddress` heeft geen `operator String`, wél `operator uint32_t()`
(geverifieerd in `cores/esp32/IPAddress.h:59`). `String(WiFi.localIP())` kiest
dus de integer-overload en logt bijvoorbeeld `1677830336` in plaats van
`192.168.1.100`. `.toString()` gebruiken — zoals je in `webserver.cpp:382` wél
doet.

Twee regels eerder (`network.cpp:70`) staat bovendien een losse
`outputInfo("WIFI","IP-address: ")` die een eigen (lege) logregel wegschrijft.

### 2.6 WiFi blijft aan na een mislukte verbinding
`src/network.cpp:47-74`

Het faalpad op `network.cpp:60-61` returnt zonder `WiFi.mode(WIFI_OFF)`. In
OFFLINE mode gaat de ESP32 daarna meteen de deep sleep in (`main.cpp:111`) — de
radio verbruikt dan nog steeds stroom tot het moment van slapen, en bij de
`connectWifi` in `sensorReading()` (`main.cpp:40`) blijft de interface na een
mislukking actief tot de volgende cyclus. Precies het scenario waar je
power-budget het strakst is.

Ook: er is geen check op een lege SSID — met een niet-geconfigureerde WiFi
wacht je elke keer de volle 10 s timeout af.

### 2.7 Deep-sleep interval telt de wakkere tijd niet mee
`src/main.cpp:111`

`deepSleepSeconds(config.offline_measurement_interval_seconds)` slaapt altijd de
volle 600 s, bovenop de tijd die wakker werd doorgebracht (sensor + BMS + soms
WiFi en upload, makkelijk 15-30 s). Je meetinterval loopt daardoor weg en de
metingen zijn niet equidistant.

**Fix-richting:** `interval - (millis() / 1000)` aftrekken, met een ondergrens.

---

## 3. Kleinere bugs en opruimwerk

### 3.1 OFFLINE mode is op dit moment onbereikbaar
`src/config.cpp:51`, `src/config.cpp:77`, `src/config.cpp:80-126`

Zowel `loadConfig()` als `loadDefaultConfig()` zetten `config.mode = MODE_ONLINE`
hard. `saveConfig()` schrijft `mode` helemaal niet weg. Alle OFFLINE-code in
`main.cpp:100-112` is dus momenteel dode code. Dat klopt met je TODO
(optocoupler-detectie moet nog), maar is makkelijk te vergeten.

### 3.2 Debug-regel blijft in het log staan
`src/main.cpp:74`

`outputWarning("MAIN","test");` schrijft bij elke boot een nep-waarschuwing naar
zowel `log.txt` als `problems.txt`.

### 3.3 `printConfig()` mist newlines
`src/config.cpp:156`, `:165`, `:182`

```cpp
outputSerial(config.offlineWifiPassword.isEmpty() ? "<empty>" : "<set>\n");
```
De `\n` zit alleen in de `"<set>"`-tak. Bij een leeg wachtwoord loopt de
uitvoer door op dezelfde regel. Drie keer dezelfde fout.

### 3.4 `extern Config config;` staat er twee keer
`src/config.h:34` en `src/config.h:41`

Onschadelijk, maar slordig.

### 3.5 Inconsistente JSON-defaults
`src/config.cpp:44-47`

De Cloudflare-velden gebruiken `.as<String>()` terwijl alle andere velden
`| ""` gebruiken. Trek dat gelijk, dan is het gedrag bij een ontbrekende key
gegarandeerd hetzelfde.

### 3.6 `saveConfig()` kan de config slopen bij stroomuitval
`src/config.cpp:107`

`LittleFS.open(..., FILE_WRITE)` truncate het bestand meteen. Gaat de stroom er
tijdens het schrijven af, dan is `settings.json` leeg of half. Veiliger:
schrijven naar `settings.json.tmp` en daarna `rename()`.

### 3.7 `static` functies gedeclareerd in een header
`src/bms.h:89-90`

```cpp
static void copyStr(char *dst, size_t dstSize, const uint8_t *src, size_t n);
static size_t jkFieldSize(uint8_t id);
```
Elke translation unit die `bms.h` include krijgt een declaratie met interne
linkage zonder definitie. Dat levert `-Wunused-function` warnings op en een
link-fout zodra iemand ze buiten `bms.cpp` gebruikt. Deze twee horen alleen in
`bms.cpp` (waar ze al `static` staan).

### 3.8 Escaping ontbreekt in het InfluxDB line protocol
`src/influxdb.cpp:184-185`

`config.deviceName` wordt als tag-waarde gebruikt zonder escaping. Spaties,
komma's en `=` zijn speciale tekens in het line protocol; een device name als
`boot monitor` maakt de hele regel ongeldig en de batch wordt afgewezen.

### 3.9 Script draait voordat de DOM bestaat
`src/webserver.cpp:83-111`

Het `<script>`-blok staat tussen `</head>` en `<body>` (ongeldige plaatsing) en
roept `updateData()` direct aan. Op dat moment bestaan de `<span>`-elementen nog
niet, dus `document.getElementById(...)` geeft `null` en de functie gooit —
opgevangen door de `catch`. De eerste update gaat dus altijd verloren; pas na
2 s verschijnt er data. Zet het script onderaan de `<body>` of gebruik `defer`.

### 3.10 Geen link naar de logpagina
`src/webserver.cpp:116`, `src/webserver.cpp:326`

`/log` is geregistreerd maar nergens gelinkt vanaf het dashboard. Er is ook geen
`server.onNotFound()` handler.

### 3.11 Instellingen worden pas na een reboot actief
`src/webserver.cpp:625-636`

Na `saveConfig()` wordt er niets opnieuw toegepast — een nieuwe SSID vereist een
handmatige herstart. Overweeg een reconnect of een reboot-knop.

### 3.12 Elke logregel opent en sluit het bestand
`src/output.cpp:87-106`

`appendLine()` doet per regel een `exists()`, soms een `open`/`close` om het
bestand aan te maken, en dan nog een `open`/`append`/`close`. `FILE_APPEND`
maakt het bestand zelf al aan, dus de `exists`-check op regel 89-93 is
overbodig. Bij een meetinterval van 2 s is dit ook een flash-wear-factor (zie
1.3).

### 3.13 Ongebruikte code
- `initWifi()` — `network.cpp:6`
- `scanWifi()` — `network.cpp:13`
- `outputError()` — `output.cpp:161`
- `debugBMSRead()` — `bms.cpp:344`
- `clearMeasurements()` — `storage.cpp:344`
- `findNonValidTimeDataPointFilePosition()` — `storage.cpp:112` (duplicaat, zie 1.5)
- `getUnixTime()` — `clock.cpp:36` (duplicaat, zie 1.7)

---

## 4. Aandachtspunten zonder directe bug

- **`DataPoint` wordt binair weggeschreven zonder versie-marker**
  (`storage.cpp:101`). Verander je ooit een veld in de struct, dan wordt elk
  bestaand record in `measurements.bin` onleesbaar — zonder dat de code dat
  merkt. Een magic byte + versienummer aan het begin van het bestand (of per
  record) voorkomt dat.
- **Bestandsgrootte moet een veelvoud van `DATA_POINT_SIZE` zijn.** Alle
  posities worden daarop berekend. Eén afgebroken write (stroomuitval) zet het
  bestand permanent uit de pas; alle verdere reads zijn misaligned. Overweeg bij
  het opstarten `file.size() % DATA_POINT_SIZE` te controleren en af te kappen.
- **`RTC_DATA_ATTR` overleeft alleen deep sleep** — niet een power-on reset,
  brownout of watchdog. Tot 6 metingen (en met 1.2 ook de id-teller) gaan
  verloren bij een spanningsdip. Op een boot met een accu die in bescherming kan
  schieten is dat een reëel scenario.
- **`uploadDataPoints()` blokkeert de loop.** `syncTime()` kan 20 s duren
  (`clock.cpp:18`) en de HTTP-POST 5 s (`influxdb.cpp:96`). In ONLINE mode staat
  de webserver daardoor elke 6 metingen ongeveer een halve minuut stil.
- **`createInfluxMultiLine()`** (`influxdb.cpp:121`) bouwt een String van ~10 KB
  met herhaalde `+=` zonder `reserve()` — veel reallocaties en heap-fragmentatie.
  Hetzelfde geldt voor `handleRoot()`, dat met honderden `+=` een pagina van
  ~6 KB opbouwt.
- **Upload-frequentie wijkt af van de README.** Er wordt geüpload bij elke flush
  (elke 6 metingen), dus in ONLINE mode elke ~12 s in plaats van het beschreven
  uur.
