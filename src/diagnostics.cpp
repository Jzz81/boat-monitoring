#include "diagnostics.h"

#include <WiFi.h>

#include "config.h"
#include "network.h"
#include "influxdb.h"
#include "storage.h"
#include "output.h"

namespace {

enum class Phase {
    IDLE,
    CONNECTING,   // poging naar het testnetwerk loopt
    RESTORING     // terug naar de oorspronkelijke verbinding
};

Phase     phase  = Phase::IDLE;
TestState state  = TestState::IDLE;

// Bovengrens op het aantal batches per forceeractie. Puur een vangnet: zonder
// grens zou een record dat om wat voor reden dan ook niet als geupload
// gemarkeerd raakt, een oneindige lus opleveren.
constexpr uint32_t MAX_FORCED_BATCHES = 200;

bool     uploadRunning = false;
uint32_t uploadBatches = 0;
uint32_t uploadRecords = 0;

String testName;
String testMessage;

String testSsid;
String testPassword;
String restoreSsid;
String restorePassword;

String stateText()
{
    switch (state)
    {
        case TestState::RUNNING: return "running";
        case TestState::PASSED:  return "passed";
        case TestState::FAILED:  return "failed";
        default:                 return "idle";
    }
}

String jsonEscaped(const String& input)
{
    String out;
    out.reserve(input.length() + 8);

    for (size_t i = 0; i < input.length(); i++)
    {
        const char c = input[i];

        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if ((uint8_t)c < 0x20) out += ' ';
        else out += c;
    }

    return out;
}

}  // namespace

void startWifiTest(bool online)
{
    if (phase != Phase::IDLE) return;

    testName     = online ? "Online wifi" : "Offline wifi";
    testSsid     = online ? config.onlineWifiSsid     : config.offlineWifiSsid;
    testPassword = online ? config.onlineWifiPassword : config.offlineWifiPassword;

    if (testSsid.isEmpty())
    {
        state       = TestState::FAILED;
        testMessage = "Geen SSID geconfigureerd voor dit netwerk.";
        return;
    }

    // Onthouden waar we straks weer naartoe moeten.
    restoreSsid     = config.onlineWifiSsid;
    restorePassword = config.onlineWifiPassword;

    state       = TestState::RUNNING;
    testMessage = "Verbinden met " + testSsid + "...";
    phase       = Phase::CONNECTING;

    outputInfo("DIAG", "WiFi-test gestart voor " + testSsid);

    startConnectAttempt(testSsid, testPassword, fallbackApActive());
}

void startInfluxTest()
{
    if (phase != Phase::IDLE) return;

    testName = "InfluxDB";
    state    = TestState::RUNNING;

    // Dit blokkeert tot de HTTP-timeout (5 s). Voor een handmatige test is
    // dat acceptabel; de radio hoeft er niet voor omgeschakeld te worden.
    String message;
    const bool ok = testInfluxConnection(message);

    state       = ok ? TestState::PASSED : TestState::FAILED;
    testMessage = message;

    outputInfo("DIAG", "InfluxDB-test: " + String(ok ? "geslaagd" : "mislukt"));
}

void startForcedUpload()
{
    if (uploadRunning || phase != Phase::IDLE) return;

    testName = "Upload";

    if (WiFi.status() != WL_CONNECTED)
    {
        state       = TestState::FAILED;
        testMessage = "Geen WiFi-verbinding.";
        return;
    }

    state         = TestState::RUNNING;
    testMessage   = "Bezig met uploaden...";
    uploadRunning = true;
    uploadBatches = 0;
    uploadRecords = 0;

    outputInfo("DIAG", "Handmatige upload gestart");
}

// Verwerkt één batch per aanroep, zodat handleWebServer() er tussendoor aan
// toe komt en de statuspagina blijft reageren.
static void pollForcedUpload()
{
    const int sent = uploadDataPoints(true);

    if (sent < 0)
    {
        uploadRunning = false;
        state         = TestState::FAILED;
        testMessage   = "Upload mislukt na " + String(uploadRecords) +
                        " record(s). Zie het systeemlog.";

        outputWarning("DIAG", testMessage);
        return;
    }

    if (sent == 0)
    {
        uploadRunning = false;
        state         = TestState::PASSED;
        testMessage   = (uploadRecords == 0)
            ? "Niets te uploaden; alles stond al in InfluxDB."
            : String(uploadRecords) + " record(s) verwerkt in " +
              String(uploadBatches) + " batch(es). Records met een ongeldige "
              "timestamp zijn alleen opgeruimd, niet verstuurd; die staan als "
              "waarschuwing in het log.";

        outputInfo("DIAG", testMessage);
        return;
    }

    uploadRecords += (uint32_t)sent;
    uploadBatches++;

    testMessage = String(uploadRecords) + " record(s) verwerkt...";

    if (uploadBatches >= MAX_FORCED_BATCHES)
    {
        uploadRunning = false;
        state         = TestState::FAILED;
        testMessage   = "Gestopt na " + String(uploadBatches) +
                        " batches (" + String(uploadRecords) +
                        " record(s)). Start opnieuw om verder te gaan.";

        outputWarning("DIAG", testMessage);
    }
}

void pollDiagnostics()
{
    if (uploadRunning)
    {
        pollForcedUpload();
        return;
    }

    if (phase == Phase::IDLE) return;

    const WifiAttempt attempt = pollConnectAttempt();

    if (attempt == WifiAttempt::CONNECTING) return;

    if (phase == Phase::CONNECTING)
    {
        if (attempt == WifiAttempt::CONNECTED)
        {
            state       = TestState::PASSED;
            testMessage = "Verbonden met " + testSsid +
                          " (RSSI " + String(WiFi.RSSI()) + " dBm, IP " +
                          wifiIpString() + ").";
        }
        else
        {
            state       = TestState::FAILED;
            testMessage = "Kon niet verbinden met " + testSsid +
                          ". Controleer SSID en wachtwoord, en of het netwerk "
                          "hier bereikbaar is.";
        }

        outputInfo("DIAG", testName + ": " + testMessage);

        // Oorspronkelijke verbinding terugzetten, tenzij we daar al op zitten.
        if (!restoreSsid.isEmpty() && restoreSsid != testSsid)
        {
            phase        = Phase::RESTORING;
            testMessage += " Oorspronkelijke verbinding wordt hersteld...";

            startConnectAttempt(restoreSsid, restorePassword, fallbackApActive());
            return;
        }

        phase = Phase::IDLE;
        return;
    }

    // Phase::RESTORING -- afloop maakt niet uit voor het testresultaat;
    // handleNetwork() pakt het vanaf hier weer op.
    phase = Phase::IDLE;

    if (attempt == WifiAttempt::CONNECTED)
    {
        testMessage.replace(" Oorspronkelijke verbinding wordt hersteld...",
                            " Oorspronkelijke verbinding is hersteld.");
    }
    else
    {
        testMessage.replace(" Oorspronkelijke verbinding wordt hersteld...",
                            " Let op: de oorspronkelijke verbinding kwam niet "
                            "terug; het apparaat probeert het zelf opnieuw.");
    }
}

bool diagnosticsBusy()
{
    // Alleen de wifi-test neemt de radio over. Een upload heeft de bestaande
    // verbinding juist nodig, dus daarvoor moet handleNetwork() gewoon zijn
    // werk blijven doen.
    return phase != Phase::IDLE;
}

String diagnosticsJson()
{
    String json = "{\"state\":\"";
    json += stateText();
    json += "\",\"name\":\"";
    json += jsonEscaped(testName);
    json += "\",\"message\":\"";
    json += jsonEscaped(testMessage);
    json += "\"}";

    return json;
}
