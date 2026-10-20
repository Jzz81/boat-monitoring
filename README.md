# boat-monitoring
Boat monitoring software for ESP32 controller
Setup: 
Seeed XIAO ESP32C3
2x SHT31 temp/hum sensors (inside and outside air) (I2C connection)
connected to JK BMS (UART connection)
optocoupler for 12V power detection (main switch)

Function:
The sensor has 2 functions. 
When the boat is unoccupied (mode OFFLINE), the power budget is limited. Measurements every 10 minutes, store values.
Every hour, try connecting to WiFi and send measurements to home server (InfluxDB), write stored values to flash mem.
In between measurements, go to deep sleep.
When the boat is occupied (mode ONLINE), the power budget is much bigger. Measurements every few seconds (10?).
Still keep storing 10 minute data points, upload every hour. Keep connected to on-board wifi network (if available).
Start minimal webserver with a page to change settings (eg. WiFi credentials), some debugging (status), and maybe 
BT connection.

System modes:

OFFLINE (main switch off):
- Low power
- Deep sleep
- Measurement interval: 10 min
- WiFi attempt: 1x/hour

ONLINE (main switch on):
- No deep sleep (or shorter sleep)
- Fast measurements
- Local web interface
- WiFi always available if possible
- WiFi upload to NMEA gateway

functions:
Setup (initialize and self test)
Loop (general loop of the sensor)
read_env_data (read temp/hum from inside and outside sensors)
read_BMS_data (read battery data, eg. volt, SOC, etc.)
store_data_point (store the values in RTC memory)
write_data (store data points in RTC mem to flash mem)
wifi connect (try to connect to public WiFi or on board WiFi network, depending on mode)
send_data (send the data to the home server, if confirm, store last succesfull upload)
sync_time (if connected to wifi, sync time of the sensor)
purge_data (delete data if more than 2 weeks old and if succesfully uploaded)

Version 0.1:
OFFLINE MODE:
* One sensor reliable connected (SHT31) via I2C.
* 6 measurements are stored in RTC mem buffer, after that the buffer is flushed to flash storage
* wifi connection enabled
* time sync enabled
* reliable upload to InfluxDB database (once every 6 measurements)

Pinout and wiring:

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



UART communication with JK B2A8S20P-HC BMS

                UART-TTL
┌──────────┐                ┌─────────┐
│          │<----- RX ----->│         │
│  JK-BMS  │<----- TX ----->│ ESP32/  │
│          │<----- GND ---->│ ESP8266 │<-- 3.3V
│          │                │         │<-- GND
└──────────┘                └─────────┘

# UART-TTL (GPS) socket (4 Pin, JST 1.25mm pitch)
┌─── ─────── ────┐
│                │
│ O   O   O   O  │
│GND  RX  TX VBAT│
└────────────────┘
  │   │   │
  │   │   └─── D7 (`rx_pin`) (yellow)
  │   └─────── D6 (`tx_pin`) (green)
  └─────────── GND (black)

