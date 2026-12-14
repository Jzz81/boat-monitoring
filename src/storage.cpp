/*
code for storage of data
- short term storage in RTC
- longer storage in flash mem (with LittleFS)
*/
#include "storage.h"
#include <LittleFS.h>
#include "output.h"

RTC_DATA_ATTR DataPoint rtcBuffer[6];
RTC_DATA_ATTR int rtcCount = 0;

namespace {

const char* MEASUREMENTS_PATH     = "/measurements.bin";
const char* MEASUREMENTS_TMP_PATH = "/measurements.tmp";
const char* MEASUREMENTS_BAK_PATH = "/measurements.bak";

// Schrijft de header aan het begin van een net geopend, leeg bestand.
bool writeHeaderTo(File& file)
{
    const MeasurementsHeader header = {
        MEASUREMENTS_MAGIC,
        MEASUREMENTS_VERSION,
        (uint16_t)DATA_POINT_SIZE
    };

    return file.write((const uint8_t*)&header, MEASUREMENTS_HEADER_SIZE)
               == MEASUREMENTS_HEADER_SIZE;
}

// Zorgt dat het bestand bestaat en met een header begint, zodat het eerste
// record niet op offset 0 terechtkomt.
bool ensureHeader()
{
    if (LittleFS.exists(MEASUREMENTS_PATH))
    {
        File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
        const bool complete = file && file.size() >= MEASUREMENTS_HEADER_SIZE;
        if (file) file.close();
        if (complete) return true;
    }

    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_WRITE);   // maakt aan / leegt
    if (!file)
    {
        outputWarning("STORAGE", "Kan measurements.bin niet aanmaken");
        return false;
    }

    const bool ok = writeHeaderTo(file);
    file.close();

    if (ok)
    {
        outputInfo("STORAGE", "measurements.bin aangemaakt, versie " +
                              String(MEASUREMENTS_VERSION));
    }
    return ok;
}

// Ruimte die vrij moet blijven voor logbestanden en config.
constexpr size_t COMPACT_RESERVE = 32 * 1024;

// Geeft aan of /measurements.bin in een bekende, geldige staat verkeert.
// Zolang dit false is, mag niets op berekende posities in het bestand
// schrijven: de recordgrenzen liggen dan niet waar de code denkt.
bool measurementsReady = false;

/*
Schrijft het bestand opnieuw met een verse header, en kopieert alleen hele
records vanaf 'dataStart'.

Een volledige kopie vraagt tijdelijk 2x de bestandsgrootte vrij. Bij een
bestand dat al bijna de hele partitie vult, kan dat niet. Past het niet, dan
worden alleen de nog niet geuploade records overgenomen: de rest staat al in
InfluxDB en heeft lokaal geen functie meer. Past zelfs dat niet volledig,
dan blijven de nieuwste records over.
*/
bool compactWithHeader(size_t dataStart, const char* reason)
{
    File src = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
    if (!src)
    {
        outputWarning("STORAGE", String(reason) + ": kan bronbestand niet openen");
        return false;
    }

    const size_t total = src.size();
    const size_t count = (total > dataStart)
                             ? (total - dataStart) / DATA_POINT_SIZE
                             : 0;

    // Pass 1: hoeveel records wachten nog op upload?
    size_t    pending = 0;
    DataPoint data;

    for (size_t i = 0; i < count; i++)
    {
        if (!src.seek(dataStart + i * DATA_POINT_SIZE)) break;
        if (src.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE) break;
        if (!data.uploaded) pending++;
    }

    // Hoeveel records passen er naast het origineel?
    const size_t totalBytes = LittleFS.totalBytes();
    const size_t usedBytes  = LittleFS.usedBytes();
    const size_t freeBytes  = (totalBytes > usedBytes) ? (totalBytes - usedBytes) : 0;
    const size_t budget     = (freeBytes > COMPACT_RESERVE + MEASUREMENTS_HEADER_SIZE)
                                  ? (freeBytes - COMPACT_RESERVE - MEASUREMENTS_HEADER_SIZE)
                                  : 0;
    const size_t maxRecords = budget / DATA_POINT_SIZE;

    bool   pendingOnly = false;
    size_t keep        = count;

    if (keep > maxRecords)
    {
        // Volledige kopie past niet: alleen wat nog geupload moet worden.
        pendingOnly = true;
        keep        = pending;

        outputWarning("STORAGE",
            String(reason) + ": " + String((unsigned)(total / 1024)) +
            " KB past niet naast " + String((unsigned)(freeBytes / 1024)) +
            " KB vrij. Alleen de " + String((unsigned)pending) +
            " nog niet geuploade record(s) worden overgenomen.");
    }

    if (keep > maxRecords)
    {
        // Zelfs de wachtrij past niet volledig: nieuwste records voorrang.
        outputWarning("STORAGE",
            String(reason) + ": ook de wachtrij past niet, de oudste " +
            String((unsigned)(keep - maxRecords)) + " record(s) gaan verloren.");

        keep = maxRecords;
    }

    const size_t skipPending = pendingOnly ? (pending - keep) : 0;

    LittleFS.remove(MEASUREMENTS_TMP_PATH);

    File dst = LittleFS.open(MEASUREMENTS_TMP_PATH, FILE_WRITE);
    if (!dst)
    {
        src.close();
        outputWarning("STORAGE", String(reason) + ": kan tijdelijk bestand niet openen");
        return false;
    }

    // Pass 2: schrijven.
    bool   ok          = writeHeaderTo(dst);
    size_t written     = 0;
    size_t seenPending = 0;

    for (size_t i = 0; ok && i < count && written < keep; i++)
    {
        if (!src.seek(dataStart + i * DATA_POINT_SIZE))
        {
            ok = false;
            break;
        }
        if (src.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE)
        {
            ok = false;
            break;
        }

        if (pendingOnly)
        {
            if (data.uploaded) continue;
            if (seenPending++ < skipPending) continue;
        }

        ok = dst.write((const uint8_t*)&data, DATA_POINT_SIZE) == DATA_POINT_SIZE;
        if (ok) written++;
    }

    src.close();
    dst.close();

    if (!ok)
    {
        LittleFS.remove(MEASUREMENTS_TMP_PATH);
        outputWarning("STORAGE", String(reason) + " mislukt, origineel behouden");
        return false;
    }

    if (!LittleFS.remove(MEASUREMENTS_PATH) ||
        !LittleFS.rename(MEASUREMENTS_TMP_PATH, MEASUREMENTS_PATH))
    {
        outputWarning("STORAGE", String(reason) + ": vervangen van het bestand mislukt");
        return false;
    }

    outputInfo("STORAGE", String(reason) + ": " + String((unsigned)written) +
                          " van " + String((unsigned)count) + " record(s) behouden");
    return true;
}

}  // namespace

bool initStorage(bool format)
{
    // Nog niet via output* loggen: dat schrijft naar /log.txt en het
    // bestandssysteem is hier nog niet gemount.
    Serial.println("Starting LittleFS...");

    const bool mounted = format
        ? LittleFS.begin(true)
        : LittleFS.begin(false, "/littlefs", 10, "spiffs");

    if (!mounted)
    {
        Serial.println("LittleFS mount FAILED");
        return false;
    }

    const size_t totalBytes = LittleFS.totalBytes();
    const size_t usedBytes  = LittleFS.usedBytes();

    outputInfo("STORAGE", "LittleFS gemount: " + String((unsigned)(usedBytes / 1024)) +
                          " van " + String((unsigned)(totalBytes / 1024)) + " KB in gebruik");

    // Een probleem met measurements.bin is geen mount-probleem; apart melden
    // zodat het log niet ten onrechte zegt dat het bestandssysteem stuk is.
    if (!initMeasurementsFile())
    {
        outputWarning("STORAGE", "measurements.bin is niet bruikbaar");
    }

    return true;
}

bool initMeasurementsFile()
{
    // Reservekopie uit een oudere firmwareversie opruimen: die wordt niet
    // meer gemaakt en telt alleen maar mee in de opslagdruk.
    if (LittleFS.exists(MEASUREMENTS_BAK_PATH))
    {
        outputWarning("STORAGE", "Oude measurements.bak gevonden en verwijderd");
        LittleFS.remove(MEASUREMENTS_BAK_PATH);
    }

    if (!LittleFS.exists(MEASUREMENTS_PATH))
    {
        // Nog geen metingen. De header wordt bij de eerste schrijfactie gezet.
        measurementsReady = true;
        return true;
    }

    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
    if (!file)
    {
        outputWarning("STORAGE", "Kan measurements.bin niet openen");
        return false;
    }

    const size_t fileSize = file.size();

    MeasurementsHeader header = {};
    bool hasMagic = false;

    if (fileSize >= MEASUREMENTS_HEADER_SIZE &&
        file.read((uint8_t*)&header, MEASUREMENTS_HEADER_SIZE) == MEASUREMENTS_HEADER_SIZE)
    {
        hasMagic = (header.magic == MEASUREMENTS_MAGIC);
    }

    file.close();

    // Geen magic: bestand van vóór de versionering. De recordindeling is
    // dezelfde, alleen de header ontbreekt, dus de metingen blijven bruikbaar.
    if (!hasMagic)
    {
        outputWarning("STORAGE",
            "measurements.bin zonder header gevonden, migreren naar versie " +
            String(MEASUREMENTS_VERSION));

        if (compactWithHeader(0, "Migratie")) return (measurementsReady = true);

        // Mislukt de migratie, dan mag het oude bestand niet blijven staan:
        // de rest van de code rekent posities vanaf een header die er niet
        // is, en zou records op verkeerde grenzen lezen en overschrijven.
        outputError("STORAGE",
            "Migratie mislukt. measurements.bin wordt gewist, anders worden "
            "records op verkeerde posities gelezen.");

        LittleFS.remove(MEASUREMENTS_PATH);

        return (measurementsReady = ensureHeader());
    }

    // Andere versie of andere recordgrootte: de inhoud is niet te
    // interpreteren. Niet raden, maar opzijzetten.
    if (header.version != MEASUREMENTS_VERSION ||
        header.recordSize != DATA_POINT_SIZE)
    {
        outputWarning("STORAGE",
            "measurements.bin heeft versie " + String(header.version) +
            " met records van " + String(header.recordSize) + " bytes; verwacht versie " +
            String(MEASUREMENTS_VERSION) + " met " + String((unsigned)DATA_POINT_SIZE) +
            " bytes. Het bestand wordt verwijderd.");

        // Bewust geen reservekopie: het apparaat kan een oude indeling niet
        // lezen en er is geen manier om het bestand eraf te halen. Een
        // onleesbare kopie zou alleen ruimte kosten en de drukberekening van
        // purgeOldData() scheeftrekken. Upload daarom vooraf handmatig via
        // de knop op /connections.
        LittleFS.remove(MEASUREMENTS_PATH);

        return (measurementsReady = ensureHeader());
    }

    // Juiste versie. Eindigt het bestand op een recordgrens? Een half
    // geschreven record na een stroomuitval zet anders alle posities
    // permanent uit de pas.
    const size_t dataBytes = fileSize - MEASUREMENTS_HEADER_SIZE;

    if (dataBytes % DATA_POINT_SIZE != 0)
    {
        outputWarning("STORAGE",
            "measurements.bin eindigt midden in een record (" +
            String((unsigned)(dataBytes % DATA_POINT_SIZE)) +
            " losse bytes), afkappen");

        return (measurementsReady = compactWithHeader(MEASUREMENTS_HEADER_SIZE, "Afkappen"));
    }

    outputInfo("STORAGE", "measurements.bin versie " + String(header.version) +
                          ", " + String((unsigned)(dataBytes / DATA_POINT_SIZE)) +
                          " record(s)");

    measurementsReady = true;
    return true;
}

bool lastStoredId(uint32_t& id)
{
    // Find the last stored ID in Flash memory
    bool found = false;

    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);

    if (file)
    {
        if (file.size() >= MEASUREMENTS_HEADER_SIZE + DATA_POINT_SIZE)
        {
            size_t lastPosition = file.size() - DATA_POINT_SIZE;

            if (file.seek(lastPosition))
            {
                DataPoint data;

                if (file.read((uint8_t*)&data, DATA_POINT_SIZE) == DATA_POINT_SIZE)
                {
                    id = data.id;
                    found = true;

                    outputInfo("STORAGE",
                        "Found last data point in flash, id is: " + String(id));
                }
            }
        }

        file.close();
    }
    else
    {
        outputWarning("STORAGE",
            "File '/measurements.bin' could not be read. Checking RTC memory.");
    }

    // Check RTC memory, even if the file was not found
    if (rtcCount > 0)
    {
        uint32_t rtcLastId = rtcBuffer[0].id;

        for (size_t i = 1; i < rtcCount; i++)
        {
            if (rtcBuffer[i].id > rtcLastId)
            {
                rtcLastId = rtcBuffer[i].id;
            }
        }

        if (!found || rtcLastId > id)
        {
            id = rtcLastId;
            found = true;
        }
    }

    if (found)
    {
        outputInfo("STORAGE",
            "Last stored ID found: " + String(id));
    }
    else
    {
        outputWarning("STORAGE",
            "No data points found in Flash or RTC memory.");
    }

    return found;
}

StorageResult storeDataPoint(const DataPoint& data)
{
    if (rtcCount >= (int)RTC_BUFFER_SIZE)
    {
        //last flush did not succeed. Drop oldest measurement to prevent buffer overflow.
        for (size_t i = 1; i < RTC_BUFFER_SIZE; i++) rtcBuffer[i-1] = rtcBuffer[i];
        rtcCount = RTC_BUFFER_SIZE - 1;
        outputWarning("STORAGE", "Flush failed, buffer full, replaced oldest measurement in buffer.");
    }
    rtcBuffer[rtcCount++] = data;
    if (rtcCount < RTC_BUFFER_SIZE) return StorageResult::BUFFERED;

    const size_t written = writeRTCBufferToFlash();
    // purge only what is written to flash out of the buffer. Leave the rest for next attempt
    for (size_t i = written; i < (size_t)rtcCount; i++)
    {
        rtcBuffer[i - written] = rtcBuffer[i];
    }
    rtcCount -= written;

    return written > 0 ? StorageResult::FLUSHED : StorageResult::ERROR;
}

size_t writeRTCBufferToFlash()
{
    //try to write all Data points in RTC to flash memory; return amount succeeeded.
    size_t written = 0;

    for (int i = 0; i < rtcCount; i++){
        if (!writeDataToFlash(rtcBuffer[i])) break;
        outputInfo("STORAGE", "written data with id: " + String(rtcBuffer[i].id) + " to flash (success).");
        written++;
    }
    if (written < (size_t)rtcCount)
    {
        outputWarning("STORAGE","Only " + String((unsigned)written) + " of " + 
                String(rtcCount) + " data points succesfully written to flash.");
    }

    return written;
}

bool writeDataToFlash(const DataPoint& data)
{
    // Zonder deze check zou het eerste record op offset 0 belanden en het
    // bestand dus zonder header ontstaan.
    if (!ensureHeader()) return false;

    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_APPEND);

    if (!file){
        outputWarning("STORAGE", "Kan measurements.bin niet openen");
        return false;
    }
    size_t written = file.write(
        (const uint8_t*)&data,
        DATA_POINT_SIZE
    );

    file.close();

    return written == DATA_POINT_SIZE;
}

int findNonValidTimeDataPointFilePosition(size_t& position)
{
    //wil find the first DataPoint in the 'measurements.bin' file where time is not valid
    //return 0 if one is found (position stored in reference 'position')
    //return -1 on error
    //return -2 if no non-valid time values are present.
    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
    if (!file) 
    {
        return -1;
    }

    size_t fileSize = file.size();
    position = file.size();

    while(fileSize >= MEASUREMENTS_HEADER_SIZE + DATA_POINT_SIZE)
    {
        fileSize -= DATA_POINT_SIZE;
        
        if (!file.seek(fileSize))
        {
            file.close();
            return -1;
        }

        DataPoint data;
        
        if (file.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE)
        {
            file.close();
            return -1;
        }

        if (data.time_valid)
        {
            if (position == file.size())
            {
                file.close();
                return -2;
            }
            file.close();
            return 0;
        } else {
            position = fileSize;
        }
    }
    // The whole file consisted of non-uploaded datapoints.
    if (position != file.size())
    {
        file.close();
        return 0;
    }

    file.close();
    return -2;

}

int findUploadDatapointFilePosition(size_t& position)
{
    //wil find the first upload candidate in the 'measurements.bin' file.
    //return 0 if one is found (position stored in reference 'position')
    //return -1 on error
    //return -2 if no upload candidates are present.
    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
    if (!file) 
    {
        return -1;
    }

    size_t fileSize = file.size();
    position = file.size();

    while(fileSize >= MEASUREMENTS_HEADER_SIZE + DATA_POINT_SIZE)
    {
        fileSize -= DATA_POINT_SIZE;
        
        if (!file.seek(fileSize))
        {
            file.close();
            return -1;
        }

        DataPoint data;
        
        if (file.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE)
        {
            file.close();
            return -1;
        }

        if (data.uploaded)
        {
            if (position == file.size())
            {
                file.close();
                return -2;
            }
            file.close();
            return 0;
        } else {
            position = fileSize;
        }
    }
    // The whole file consisted of non-uploaded datapoints.
    if (position != file.size())
    {
        file.close();
        return 0;
    }

    file.close();
    return -2;
}

bool readDataPoint(size_t& position, DataPoint& data)
{
    //read a datapoint from the 'measurements.bin' file
    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
    if (!file) 
    {
        return false;
    }

    if (!file.seek(position))
    {
        file.close();
        return false;
    }
    
    if (file.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE)
    {
        file.close();
        return false;
    }

    return true;
}

bool markAsUploaded(size_t& position)
{
    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ_WRITE);
    if (!file)
        return false;

    if (!file.seek(position))
    {
        file.close();
        return false;
    }
    DataPoint data;

    // DataPoint lezen
    if (file.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE)
    {
        file.close();
        return false;
    }

    data.uploaded = true;

    if (!file.seek(position))
    {
        file.close();
        return false;
    }

    size_t written = file.write(
        (const uint8_t*)&data,
        DATA_POINT_SIZE
    );

    file.close();

    return written == DATA_POINT_SIZE;

}

uint32_t correctDriftedTimestamps(uint32_t anchor,
                                  uint32_t driftedNow,
                                  uint32_t trueNow)
{
    // Zonder geldig anker of zonder verstreken tijd valt er niets te schalen.
    if (anchor == 0 || driftedNow <= anchor || trueNow <= anchor) return 0;

    // Deze functie schrijft op zelf berekende posities. Staat het bestand
    // niet in een bekende staat, dan liggen de recordgrenzen ergens anders
    // en zou dat de metingen slopen.
    if (!measurementsReady)
    {
        outputWarning("STORAGE",
            "measurements.bin niet in geldige staat, driftcorrectie overgeslagen");
        return 0;
    }

    const double driftedElapsed = (double)(driftedNow - anchor);
    const double trueElapsed    = (double)(trueNow - anchor);
    const double factor         = trueElapsed / driftedElapsed;

    // Een factor ver buiten 1 wijst niet op drift maar op een klok die
    // helemaal niet liep. Dan liever niets aanraken.
    if (factor < 0.5 || factor > 2.0)
    {
        outputWarning("STORAGE",
            "Correctiefactor " + String(factor, 4) +
            " onwaarschijnlijk, timestampcorrectie overgeslagen");
        return 0;
    }

    uint32_t corrected = 0;

    // Metingen die nog in RTC-geheugen staan en dus nog niet in flash.
    for (int i = 0; i < rtcCount; i++)
    {
        DataPoint& data = rtcBuffer[i];

        if (data.timestamp <= anchor || data.timestamp > driftedNow) continue;

        data.timestamp = anchor +
            (uint32_t)((double)(data.timestamp - anchor) * factor + 0.5);
        corrected++;
    }

    // Metingen in flash die nog niet geüpload zijn. Records van vóór het
    // anker horen bij een eerdere sync-periode en krijgen deze factor niet:
    // die is voor hun periode niet gemeten.
    File file = LittleFS.open(MEASUREMENTS_PATH, FILE_READ_WRITE);
    if (!file) return corrected;

    const size_t fileSize = file.size();

    for (size_t pos = MEASUREMENTS_HEADER_SIZE;
         pos + DATA_POINT_SIZE <= fileSize;
         pos += DATA_POINT_SIZE)
    {
        if (!file.seek(pos)) break;

        DataPoint data;
        if (file.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE) break;

        if (data.uploaded) continue;
        if (data.timestamp <= anchor || data.timestamp > driftedNow) continue;

        data.timestamp = anchor +
            (uint32_t)((double)(data.timestamp - anchor) * factor + 0.5);

        if (!file.seek(pos)) break;
        if (file.write((const uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE) break;

        corrected++;
    }

    file.close();

    return corrected;
}

namespace {

// Beslist of één record weg mag. 'pressure' wordt eenmalig per opruimronde
// bepaald, niet per record: anders zou de 4-wekenregel halverwege het
// opruimen van betekenis veranderen.
bool isPurgeable(const DataPoint& data, uint32_t now, bool pressure)
{
    // Van voor de eerste tijdsynchronisatie. Deze records worden bij het
    // uploaden toch al afgewezen, dus ze hebben geen functie meer.
    if (data.timestamp < MIN_VALID_TIMESTAMP) return true;

    // Timestamp in de toekomst duidt op een klokfout. Leeftijd is dan niet
    // vast te stellen, dus laten staan.
    if (data.timestamp > now) return false;

    const uint32_t age = now - data.timestamp;

    if (age >= PURGE_MAX_AGE_S) return true;
    if (age >= PURGE_PRESSURE_AGE_S && pressure) return true;
    if (age >= PURGE_UPLOADED_AGE_S && data.uploaded) return true;

    return false;
}

}  // namespace

bool purgeOldData()
{
    if (!measurementsReady)
    {
        outputWarning("STORAGE", "measurements.bin niet in geldige staat, purge overgeslagen");
        return false;
    }

    if (!LittleFS.exists(MEASUREMENTS_PATH)) return true;

    const uint32_t now = (uint32_t)time(nullptr);

    if (now < MIN_VALID_TIMESTAMP)
    {
        // Zonder geldige klok is leeftijd betekenisloos; dan zouden we
        // willekeurige records weggooien.
        outputInfo("STORAGE", "Klok niet geldig, purge overgeslagen");
        return false;
    }

    const size_t totalBytes = LittleFS.totalBytes();
    const size_t usedBytes  = LittleFS.usedBytes();
    const bool   pressure   = totalBytes > 0 &&
                              (usedBytes * 100U / totalBytes) >= PURGE_PRESSURE_PERCENT;

    // Pass 1: tellen. Lezen slijt niet, schrijven wel, dus pas herschrijven
    // als het de moeite loont.
    File src = LittleFS.open(MEASUREMENTS_PATH, FILE_READ);
    if (!src)
    {
        outputWarning("STORAGE", "Purge: kan measurements.bin niet openen");
        return false;
    }

    const size_t fileSize = src.size();
    size_t count = 0, purgeable = 0;

    for (size_t pos = MEASUREMENTS_HEADER_SIZE;
         pos + DATA_POINT_SIZE <= fileSize;
         pos += DATA_POINT_SIZE)
    {
        DataPoint data;

        if (!src.seek(pos)) break;
        if (src.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE) break;

        count++;
        if (isPurgeable(data, now, pressure)) purgeable++;
    }

    if (purgeable == 0)
    {
        src.close();
        return true;
    }

    if (purgeable < PURGE_MIN_RECORDS)
    {
        src.close();
        outputInfo("STORAGE", String((unsigned)purgeable) +
                   " verlopen record(s); herschrijven vanaf " +
                   String((unsigned)PURGE_MIN_RECORDS) + ".");
        return true;
    }

    size_t keep = count - purgeable;

    // Het origineel staat er tijdens het kopieren nog, dus de blijvers
    // moeten naast het bestaande bestand passen.
    const size_t freeBytes = (totalBytes > usedBytes) ? (totalBytes - usedBytes) : 0;
    const size_t budget    = (freeBytes > COMPACT_RESERVE + MEASUREMENTS_HEADER_SIZE)
                                 ? (freeBytes - COMPACT_RESERVE - MEASUREMENTS_HEADER_SIZE)
                                 : 0;
    const size_t maxRecords = budget / DATA_POINT_SIZE;

    if (keep > maxRecords)
    {
        outputWarning("STORAGE",
            "Purge: te weinig vrije ruimte om " + String((unsigned)keep) +
            " record(s) te bewaren; de oudste " + String((unsigned)(keep - maxRecords)) +
            " gaan alsnog verloren.");

        keep = maxRecords;
    }

    LittleFS.remove(MEASUREMENTS_TMP_PATH);

    File dst = LittleFS.open(MEASUREMENTS_TMP_PATH, FILE_WRITE);
    if (!dst)
    {
        src.close();
        outputWarning("STORAGE", "Purge: kan tijdelijk bestand niet openen");
        return false;
    }

    // Pass 2: alleen de blijvers overnemen, nieuwste eerst in beeld houden.
    bool   ok       = writeHeaderTo(dst);
    size_t survived = 0;
    size_t skipped  = 0;
    const size_t extraSkip = (count - purgeable) - keep;

    for (size_t pos = MEASUREMENTS_HEADER_SIZE;
         ok && pos + DATA_POINT_SIZE <= fileSize;
         pos += DATA_POINT_SIZE)
    {
        DataPoint data;

        if (!src.seek(pos)) { ok = false; break; }
        if (src.read((uint8_t*)&data, DATA_POINT_SIZE) != DATA_POINT_SIZE) { ok = false; break; }

        if (isPurgeable(data, now, pressure)) continue;
        if (skipped < extraSkip) { skipped++; continue; }

        ok = dst.write((const uint8_t*)&data, DATA_POINT_SIZE) == DATA_POINT_SIZE;
        if (ok) survived++;
    }

    src.close();
    dst.close();

    if (!ok)
    {
        LittleFS.remove(MEASUREMENTS_TMP_PATH);
        outputWarning("STORAGE", "Purge mislukt, origineel behouden");
        return false;
    }

    if (!LittleFS.remove(MEASUREMENTS_PATH) ||
        !LittleFS.rename(MEASUREMENTS_TMP_PATH, MEASUREMENTS_PATH))
    {
        outputWarning("STORAGE", "Purge: vervangen van het bestand mislukt");
        return false;
    }

    outputInfo("STORAGE", "Purge: " + String((unsigned)(count - survived)) +
                          " van " + String((unsigned)count) +
                          " record(s) verwijderd, " + String((unsigned)survived) +
                          " over" + (pressure ? " (opslag boven " +
                          String((unsigned)PURGE_PRESSURE_PERCENT) + "%)" : ""));
    return true;
}

void printDataPoint(const DataPoint& data)
{
    Serial.print("===DATAPOINT ID: ");
    Serial.print(data.id);
    Serial.println(" ===");

    Serial.print("Timestamp: ");
    Serial.println(data.timestamp);

    Serial.print("Valid time: ");
    if (data.time_valid) {
        Serial.println("yes");
    } else {
        Serial.println("no");
    }

    Serial.print("Uptime: ");
    Serial.print(data.seconds_since_sync);
    Serial.println(" seconds");

    Serial.print("Temperature Inside: ");
    Serial.print(data.temperature_inside);
    Serial.println(" °C");

    Serial.print("Humidity Inside: ");
    Serial.print(data.humidity_inside);
    Serial.println(" %");

    Serial.print("Dewpoint Inside: ");
    Serial.print(data.dewpoint_inside);
    Serial.println(" °C");

    Serial.print("Abs. humidity Inside: ");
    Serial.print(data.abs_humidity_inside);
    Serial.println(" g/m3");

    Serial.print("Temperature Outside: ");
    Serial.print(data.temperature_outside);
    Serial.println(" °C");

    Serial.print("Humidity Outside: ");
    Serial.print(data.humidity_outside);
    Serial.println(" %");

    Serial.print("Dewpoint Outside: ");
    Serial.print(data.dewpoint_outside);
    Serial.println(" °C");

    Serial.print("Abs. humidity Outside: ");
    Serial.print(data.abs_humidity_outside);
    Serial.println(" g/m3");

    Serial.print("Battery voltage: ");
    Serial.print(data.battery_voltage);
    Serial.println(" V");

    Serial.print("Battery SOC: ");
    Serial.print(data.battery_soc);
    Serial.println(" %");

    Serial.println("---");
}

bool clearMeasurements()
{
    outputInfo("STORAGE", "Clearing measurements.bin...");

    if (!LittleFS.exists(MEASUREMENTS_PATH))
    {
        outputInfo("STORAGE", "measurements.bin bestond niet, niets te wissen.");
        return true;
    }

    if (!LittleFS.remove(MEASUREMENTS_PATH))
    {
        outputWarning("STORAGE", "Could not delete measurements.bin.");
        return false;
    }

    outputInfo("STORAGE", "measurements.bin deleted.");

    // Vers bestand met header aanmaken, zodat de staat meteen weer bekend is.
    measurementsReady = ensureHeader();

    return true;
}


