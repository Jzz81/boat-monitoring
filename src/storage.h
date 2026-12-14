#pragma once

#include <Arduino.h>

#define FILE_READ_WRITE "r+"

struct DataPoint {
    uint32_t id;

    uint32_t timestamp;
    uint32_t seconds_since_sync;//time since last time sync. For validating timestamps.
    bool time_valid; //to flag if a time is a valid time (synced to network time)

    float temperature_inside;
    float humidity_inside;
    float dewpoint_inside;       //afgeleid, zie sensors.cpp
    float abs_humidity_inside;   //g/m3, afgeleid

    float temperature_outside;
    float humidity_outside;
    float dewpoint_outside;      //afgeleid
    float abs_humidity_outside;  //g/m3, afgeleid

    float battery_voltage;
    float battery_soc;

    uint16_t bms_status_bits; //status bits of the JK BMS (parser in bms.cpp)
    uint16_t bms_warning_bits; //warning bits of the JK BMS (parser in bms.cpp)

    bool uploaded; //to flag if this data is uploaded
};

constexpr size_t DATA_POINT_SIZE = sizeof(DataPoint);

/*
Bestandsformaat van /measurements.bin

    [MeasurementsHeader][DataPoint][DataPoint]...

De header maakt een formaatwijziging herkenbaar. Zonder header worden oude
records na een wijziging van de DataPoint-struct stilzwijgend als onzin
ingelezen, omdat alle posities op DATA_POINT_SIZE worden berekend.

Verhoog MEASUREMENTS_VERSION zodra de betekenis of indeling van DataPoint
verandert. Een bestand met een andere versie wordt niet geraden, maar
opzijgezet als /measurements.bak.
*/
constexpr uint32_t MEASUREMENTS_MAGIC   = 0x54414F42;   // "BOAT" op schijf
constexpr uint16_t MEASUREMENTS_VERSION = 2;

struct MeasurementsHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t recordSize;   // sizeof(DataPoint); vangt een structwijziging
                           // zonder versieverhoging alsnog af
};

constexpr size_t MEASUREMENTS_HEADER_SIZE = sizeof(MeasurementsHeader);

//6 metingen opslaan in RTC
constexpr size_t RTC_BUFFER_SIZE = 6;

extern RTC_DATA_ATTR DataPoint rtcBuffer[RTC_BUFFER_SIZE];
extern RTC_DATA_ATTR int rtcCount;

enum class StorageResult {
    BUFFERED,
    FLUSHED,
    ERROR
};

bool initStorage(bool format = false);

// Controleert de header van /measurements.bin. Maakt hem aan waar nodig,
// migreert een bestand zonder header, en zet een bestand met een
// onbekende versie opzij. Geeft false bij een onherstelbare fout.
bool initMeasurementsFile();

// Herschaalt de timestamps van nog niet geuploade metingen die tussen twee
// synchronisaties zijn opgenomen, zodat de klokdrift eruit gerekend wordt.
// Geeft het aantal gecorrigeerde metingen terug.
uint32_t correctDriftedTimestamps(uint32_t anchor,
                                  uint32_t driftedNow,
                                  uint32_t trueNow);
bool lastStoredId(uint32_t& id);
StorageResult storeDataPoint(const DataPoint& data);
size_t writeRTCBufferToFlash();
bool writeDataToFlash(const DataPoint& data);
int findUploadDatapointFilePosition(size_t& position);
int findNonValidTimeDataPointFilePosition(size_t& position);
bool readDataPoint(size_t& position, DataPoint& data);
bool markAsUploaded(size_t& position);
/*
Opruimregels voor measurements.bin. Een record mag weg als:
  - het 2 weken oud is EN geuploade,  of
  - het 4 weken oud is EN de opslag boven PURGE_PRESSURE_PERCENT zit, of
  - het 6 weken oud is.

De middelste regel bestaat om flash-slijtage te beperken: zolang er ruimte
zat is, blijven niet-geuploade records langer staan.
*/
constexpr uint32_t PURGE_UPLOADED_AGE_S = 14UL * 24 * 3600;   // 2 weken
constexpr uint32_t PURGE_PRESSURE_AGE_S = 28UL * 24 * 3600;   // 4 weken
constexpr uint32_t PURGE_MAX_AGE_S      = 42UL * 24 * 3600;   // 6 weken

constexpr uint32_t PURGE_PRESSURE_PERCENT = 50;

/*
Pas herschrijven als er minstens zoveel records weg kunnen. Het bestand kan
alleen in zijn geheel herschreven worden, dus zonder drempel zou er elk uur
een complete herschrijfactie plaatsvinden voor een handvol verlopen records.
144 komt bij een opslaginterval van 600 s neer op ongeveer eens per dag.
*/
constexpr size_t PURGE_MIN_RECORDS = 144;

// Timestamps onder deze waarde dateren van voor de eerste tijdsynchronisatie
// en zijn onbruikbaar.
constexpr uint32_t MIN_VALID_TIMESTAMP = 1700000000;   // november 2023

bool purgeOldData();
void printDataPoint(const DataPoint& data);
// Verwijdert /measurements.bin. De header wordt bij de eerstvolgende
// meting opnieuw aangemaakt. Geeft false als het bestand bestond maar
// niet verwijderd kon worden.
bool clearMeasurements();
