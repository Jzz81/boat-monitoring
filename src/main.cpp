#include <Arduino.h>
#include "config.h"
#include "storage.h"
#include "sensors.h"
#include "measurement.h"
#include "diagnostics.h"
#include "clock.h"
#include "network.h"
#include "influxdb.h"
#include "sleep.h"
#include "webserver.h"
#include "output.h"
#include "bms.h"
#include <LittleFS.h>

uint32_t id;

constexpr uint32_t USB_BAUD = 115200;
constexpr int      WAKE_PIN = 4;

// Hoe vaak er in ONLINE mode gemeten wordt. Dit is puur de versnelheid van
// het dashboard: de webpagina pollt /api/data zelf ook elke 2 seconden.
// Hoe vaak er wordt opgeslagen staat los hiervan en komt uit de config.
constexpr uint32_t DASHBOARD_INTERVAL_MS = 2000;

// Tijd tussen achtergrondpogingen zolang er geen verbinding is.
constexpr uint32_t WIFI_RETRY_INTERVAL = 30000;

// Hoe lang een gevestigde verbinding weg mag zijn voordat het fallback-AP
// aangaat. Voorkomt dat een korte hapering meteen het netwerk omgooit.
constexpr uint32_t FALLBACK_AFTER_MS = 60000;

// Na herstel blijft het AP nog even in de lucht, zodat iemand die net
// credentials heeft ingevoerd de bevestiging en het nieuwe IP kan lezen.
constexpr uint32_t AP_GRACE_MS     = 30000;
constexpr uint32_t AP_HARD_STOP_MS = 300000;

uint32_t lastWifiRetry     = 0;
uint32_t lastSample        = 0;
uint32_t lastStore         = 0;
uint32_t disconnectedSince = 0;
uint32_t apShutdownAt      = 0;
uint32_t apHardStopAt      = 0;

RTC_DATA_ATTR SystemMode currentSystemMode = MODE_UNKNOWN;

// Credentials van de actieve mode.
static const String& currentSsid()
{
    return (currentSystemMode == MODE_ONLINE) ? config.onlineWifiSsid
                                              : config.offlineWifiSsid;
}

static const String& currentPassword()
{
    return (currentSystemMode == MODE_ONLINE) ? config.onlineWifiPassword
                                              : config.offlineWifiPassword;
}

void initializeNetwork()
{
    if (connectWifi(currentSsid(), currentPassword())) {
        serverMode        = webserverMode::MODE_NORMAL;
        disconnectedSince = 0;
        return;
    } else {
        serverMode        = webserverMode::MODE_UNKNOWN;
        disconnectedSince = millis();
    }

    //don't go to fallback in offline mode
    if (currentSystemMode == MODE_OFFLINE) return;

    serverMode = webserverMode::MODE_FALLBACK;

    if (!startFallbackAP()) {
        serverMode = webserverMode::MODE_ERROR;
        Serial.println("ERROR: Failed to start fallback AP");
    }
}

bool is12VPresent()
{
    return digitalRead(WAKE_PIN) == LOW;
}

static void syncAndUpload()
{
    if (!syncTime())
    {
        outputWarning("MAIN","Could not synchronize time. Upload skipped.");
        return;
    }
    uploadDataPoints();
}

// Slaat één datapunt op. Is de RTC-buffer daarmee vol en naar flash
// geschreven, dan is dit ook het moment om te uploaden.
static bool initializeNetworkBlocking()
{
    initializeNetwork();
    return serverMode == webserverMode::MODE_NORMAL;
}

void storeAndMaybeUpload(DataPoint& data)
{
    data.id = ++id;
    readTime(data);

    StorageResult result = storeDataPoint(data);
    printDataPoint(data);

    if (result != StorageResult::FLUSHED) return;

    outputTrimLogs();

    if (currentSystemMode == MODE_ONLINE)
    {
        // WiFi staat in ONLINE mode al.
        syncAndUpload();
    }
    else if (!initializeNetworkBlocking())
    {
        outputWarning("MAIN","Could not connect to offline wifi.");
    }
    else
    {
        syncAndUpload();
        disconnectWifi();
    }

    // Pas opruimen na het uploaden: records die zojuist zijn weggeschreven
    // tellen dan al als geuploade.
    purgeOldData();
}


static void startFallback()
{
    if (fallbackApActive()) return;

    outputWarning("MAIN", "Geen WiFi-verbinding, fallback-AP wordt gestart.");

    if (startFallbackAP())
    {
        serverMode = webserverMode::MODE_FALLBACK;
    }
    else
    {
        serverMode = webserverMode::MODE_ERROR;
        outputError("MAIN", "Starten van fallback-AP mislukt.");
    }
}

static void onWifiConnected()
{
    outputInfo("MAIN", "WiFi verbonden: " + wifiIpString());

    serverMode        = webserverMode::MODE_NORMAL;
    disconnectedSince = 0;

    // Het AP niet meteen omver trekken; eerst de bevestiging laten lezen.
    if (fallbackApActive() && apShutdownAt == 0)
    {
        apShutdownAt = millis() + AP_GRACE_MS;
        apHardStopAt = millis() + AP_HARD_STOP_MS;
    }
}

/*
Netwerkonderhoud voor loop(). Blokkeert niet: een verbindingspoging wordt
gestart en over meerdere rondes afgehandeld, zodat de webserver en de
metingen ondertussen gewoon doorlopen.
*/
void handleNetwork()
{
    // Een lopende verbindingstest heeft de radio onder handen. Niet
    // tegenwerken: die herstelt de verbinding zelf als hij klaar is.
    if (diagnosticsBusy()) return;

    // AP afbouwen zodra de coulanceperiode voorbij is en er niemand meer op
    // zit. De harde grens voorkomt dat een vergeten client hem eeuwig
    // openhoudt; dat kost stroom.
    if (apShutdownAt != 0 && fallbackApActive())
    {
        const bool graceOver = (int32_t)(millis() - apShutdownAt) >= 0;
        const bool hardStop  = (int32_t)(millis() - apHardStopAt) >= 0;

        if (hardStop || (graceOver && fallbackApClients() == 0))
        {
            stopFallbackAP();
            apShutdownAt = 0;
            apHardStopAt = 0;
        }
    }

    const WifiAttempt attempt = pollConnectAttempt();

    if (attempt == WifiAttempt::CONNECTED)
    {
        if (serverMode != webserverMode::MODE_NORMAL || disconnectedSince != 0)
        {
            onWifiConnected();
        }
        return;
    }

    if (attempt == WifiAttempt::CONNECTING) return;   // poging loopt nog

    // Geen verbinding en geen poging bezig.
    if (disconnectedSince == 0)
    {
        disconnectedSince = millis();

        if (serverMode == webserverMode::MODE_NORMAL)
        {
            outputWarning("MAIN", "WiFi-verbinding verbroken.");
        }
    }

    if (millis() - disconnectedSince >= FALLBACK_AFTER_MS) startFallback();

    // Op de achtergrond blijven proberen, ook met het AP in de lucht: het
    // primaire netwerk kan terugkomen.
    if (millis() - lastWifiRetry >= WIFI_RETRY_INTERVAL)
    {
        lastWifiRetry = millis();
        startConnectAttempt(currentSsid(), currentPassword(), fallbackApActive());
    }
}

void enterOfflineMode()
{
    outputInfo("MAIN","Enter offline mode...");

    // Metingen uit het lopende venster niet weggooien. Dit gebeurt nog vóór
    // het omzetten van de mode, zodat een eventuele upload de WiFi-verbinding
    // van ONLINE mode kan gebruiken.
    if (hasSamples())
    {
        DataPoint point = finishAccumulation();
        storeAndMaybeUpload(point);
    }

    stopWebserver();
    currentSystemMode = MODE_OFFLINE;
    deepSleepSeconds(config.offline_measurement_interval_seconds, WAKE_PIN);
}

void enterOnlineMode()
{
    outputInfo("MAIN", "Enter online mode...");
    currentSystemMode = MODE_ONLINE;
    initializeNetwork();
    syncTime();
    initWebServer();

    // Meteen meten in de eerstvolgende loop(), maar een volledig venster
    // wachten voordat het eerste gemiddelde wordt opgeslagen.
    lastSample     = millis() - DASHBOARD_INTERVAL_MS;
    lastStore      = millis();
    lastWifiRetry  = millis();
}

void startupModeSelection()
{
    esp_sleep_wakeup_cause_t wakeupCause =
        esp_sleep_get_wakeup_cause();

    esp_reset_reason_t resetReason = esp_reset_reason();

    SystemMode previousMode = currentSystemMode;

    if (wakeupCause == ESP_SLEEP_WAKEUP_TIMER)
    {
        outputInfo("MAIN","Wake up cause: deep-sleep timer");
    }
    else if (resetReason == ESP_RST_POWERON)
    {
        outputInfo("MAIN", "Normal Power-On cycle");
    }
    else
    {
        outputInfo("MAIN","GPIO wake-up or other reset");
    }

    if (is12VPresent())
    {
        outputInfo("MAIN", "Main switch is on");
        currentSystemMode = MODE_ONLINE;
    } 
    else
    {
        outputInfo("MAIN", "Main switch is off");
        currentSystemMode = MODE_OFFLINE;
    }

    if (previousMode != currentSystemMode)
    {
        if (currentSystemMode == MODE_ONLINE)
        {
            outputInfo("MAIN", "Switching to Online mode");
            enterOnlineMode();
        }
        else
        {
            outputInfo("MAIN", "Switching to Offline mode");
            enterOfflineMode();
        }
    }
}

void setup() {
    Serial.begin(USB_BAUD);
    delay(1000);
    pinMode(WAKE_PIN, INPUT);

    if (initStorage()){
        outputInfo("MAIN","LittleFS OK");
    } else {
        outputWarning("MAIN","LittleFS FAILED");
    }
    outputInfo("MAIN","=== STARTUP SENSOR ===");

    if (!loadConfig())
    {
        outputWarning("MAIN","Could not load config, reverting to default config...");
        loadDefaultConfig();
    }
    outputInfo("MAIN","config loaded.");

    if (!loadSensorCommunication()){
        outputWarning("MAIN","sensor communication failed...");
    }

    BMS_comms_init();

    startupModeSelection();

    if (!lastStoredId(id)) id = 0;

    if (currentSystemMode == MODE_OFFLINE)
    {
        DataPoint data = takeMeasurement();
        storeAndMaybeUpload(data);
        deepSleepSeconds(config.offline_measurement_interval_seconds, WAKE_PIN);
    }
}

/*
loop() draait alleen in ONLINE mode. In OFFLINE mode eindigt setup() met
deepSleepSeconds(), dat niet terugkeert; na de wake-up begint het bord
opnieuw bij setup(). Daarom staat hier geen mode-check meer.
*/
void loop()
{
    // Hoofdschakelaar uit? Dan naar OFFLINE mode (keert niet terug).
    if (!is12VPresent())
    {
        delay(100);   // korte debounce om een toevallige puls te negeren
        if (!is12VPresent())
        {
            enterOfflineMode();
            return;
        }
    }

    handleWebServer();
    pollDiagnostics();
    handleNetwork();

    // Meten voor het dashboard, en meetellen in het lopende venster.
    if (millis() - lastSample >= DASHBOARD_INTERVAL_MS)
    {
        lastSample = millis();

        DataPoint sample = takeMeasurement();
        setCurrentData(sample);
        accumulateSample(sample);
    }

    // Opslaginterval voorbij: het gemiddelde van het venster opslaan als
    // één meting.
    if (millis() - lastStore >= config.offline_measurement_interval_seconds * 1000UL)
    {
        lastStore = millis();

        if (hasSamples())
        {
            DataPoint point = finishAccumulation();
            storeAndMaybeUpload(point);
        }
        else
        {
            outputWarning("MAIN","No measurements in interval, nothing stored.");
        }
    }
}
