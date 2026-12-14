#include "network.h"
#include "output.h"
#include <WiFi.h>

static const char* FALLBACK_SSID = "Boat-Monitor-Setup";

static const IPAddress AP_IP(192, 168, 5, 1);
static const IPAddress AP_GATEWAY(192, 168, 5, 1);
static const IPAddress AP_SUBNET(255, 255, 255, 0);

// Hoe lang een niet-blokkerende poging mag duren voordat hij opgegeven wordt.
static constexpr uint32_t CONNECT_TIMEOUT_MS = 12000;

static bool     apActive       = false;
static bool     attemptRunning = false;
static bool     attemptKeepAP  = false;
static uint32_t attemptStart   = 0;

bool initWifi()
{
    WiFi.mode(WIFI_STA);
    outputInfo("WIFI","Initializing Wifi...");
    return true;
}
static String jsonEscape(const String& input)
{
    String output;
    output.reserve(input.length() + 8);

    for (size_t i = 0; i < input.length(); i++) {
        char c = input[i];

        switch (c) {
            case '"':  output += "\\\""; break;
            case '\\': output += "\\\\"; break;
            case '\b': output += "\\b";  break;
            case '\f': output += "\\f";  break;
            case '\n': output += "\\n";  break;
            case '\r': output += "\\r";  break;
            case '\t': output += "\\t";  break;

            default:
                if ((uint8_t)c < 0x20) {
                    char buf[7];
                    snprintf(buf, sizeof(buf), "\\u%04x",
                             (unsigned char)c);
                    output += buf;
                } else {
                    output += c;
                }
        }
    }

    return output;
}

String scanWifiJson()
{
    static bool scanStarted = false;

    // Start een nieuwe scan als er nog geen scan loopt.
    if (!scanStarted) {
        WiFi.scanDelete();

        int result = WiFi.scanNetworks(true, false);

        if (result == WIFI_SCAN_FAILED) {
            return "{\"status\":\"error\","
                   "\"message\":\"Scan starten mislukt\"}";
        }

        scanStarted = true;
    }

    int result = WiFi.scanComplete();

    if (result == WIFI_SCAN_RUNNING) {
        return "{\"status\":\"scanning\"}";
    }

    if (result == WIFI_SCAN_FAILED) {
        scanStarted = false;
        WiFi.scanDelete();

        return "{\"status\":\"error\","
               "\"message\":\"WiFi-scan mislukt\"}";
    }

    String json;
    json.reserve(128 + result * 100);

    json = "{\"status\":\"done\",\"networks\":[";

    for (int i = 0; i < result; i++) {
        if (i > 0) {
            json += ",";
        }

        json += "{";
        json += "\"ssid\":\"";
        json += jsonEscape(WiFi.SSID(i));
        json += "\",";
        json += "\"rssi\":";
        json += String(WiFi.RSSI(i));
        json += ",";
        json += "\"secure\":";
        json += (WiFi.encryptionType(i) == WIFI_AUTH_OPEN
                     ? "false"
                     : "true");
        json += "}";
    }

    json += "]}";

    WiFi.scanDelete();
    scanStarted = false;

    return json;
}

bool connectWifi(const String& ssid, const String& password)
{
    outputInfo("WIFI","Connecting to WiFi: " + ssid);

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());

    uint32_t start = millis();

    while (WiFi.status() != WL_CONNECTED)
    {
        if (millis() - start > 10000)
        {
            outputWarning("WIFI","WiFi connection failed");

            // Alleen de radio uitzetten als er geen AP op draait; anders
            // zou WIFI_OFF (= WIFI_MODE_NULL) de hele stack stoppen en het
            // fallback-AP meenemen.
            if (apActive) WiFi.disconnect(false, false);
            else          WiFi.mode(WIFI_OFF);

            return false;
        }

        delay(250);
        outputSerial(".");
    }

    outputSerial("\n");
    outputInfo("WIFI","WiFi connected");
    outputInfo("WIFI","IP-address: " + WiFi.localIP().toString());

    return true;
}

void startConnectAttempt(const String& ssid, const String& password, bool keepAP)
{
    if (ssid.isEmpty())
    {
        outputWarning("WIFI", "Geen SSID geconfigureerd, verbinden overgeslagen");
        attemptRunning = false;
        return;
    }

    outputInfo("WIFI", "Verbindingspoging naar: " + ssid);

    attemptKeepAP = keepAP || apActive;

    WiFi.mode(attemptKeepAP ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());

    attemptStart   = millis();
    attemptRunning = true;
}

WifiAttempt pollConnectAttempt()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        attemptRunning = false;
        return WifiAttempt::CONNECTED;
    }

    if (!attemptRunning) return WifiAttempt::IDLE;

    if (millis() - attemptStart < CONNECT_TIMEOUT_MS)
    {
        return WifiAttempt::CONNECTING;
    }

    attemptRunning = false;
    outputWarning("WIFI", "Verbindingspoging verlopen");

    // Alleen de STA-kant afbreken. Nooit WiFi.mode(WIFI_OFF): dat stopt de
    // hele stack en dus ook het fallback-AP waar de gebruiker op zit.
    WiFi.disconnect(false, false);

    if (!attemptKeepAP) WiFi.mode(WIFI_OFF);

    return WifiAttempt::FAILED;
}

bool connectAttemptRunning()
{
    return attemptRunning;
}

bool disconnectWifi()
{
    outputInfo("WIFI","Disconnecting WiFi...");

    attemptRunning = false;

    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);

    apActive = false;
    return true;
}

bool checkWifiConnected()
{
    outputSerial("Checking wifi connection...");
    if (WiFi.status() == WL_CONNECTED)
    {
        outputSerial(" connected.\n");
        return true;
    }
    outputSerial(" not connected.\n");
    return false;
}

String wifiIpString()
{
    return WiFi.localIP().toString();
}

bool startFallbackAP()
{
    outputInfo("WIFI", "Starting fallback WiFi AP...");

    // Start als accesspoint.
    WiFi.mode(WIFI_AP_STA);

    // Stel het IP-adres van de ESP32 in.
    if (!WiFi.softAPConfig(AP_IP, AP_GATEWAY, AP_SUBNET)) {
        outputWarning("WIFI", "Failed to configure fallback AP IP");
        return false;
    }

    // Geen wachtwoord = open netwerk.
    if (!WiFi.softAP(FALLBACK_SSID, nullptr)) {
        outputWarning("WIFI", "Failed to start fallback AP");
        return false;
    }

    apActive = true;

    outputInfo("WIFI", "Fallback AP started: " + String(FALLBACK_SSID));
    outputInfo("WIFI", "Open http://" + WiFi.softAPIP().toString());

    return true;
}

bool fallbackApActive()
{
    return apActive;
}

uint8_t fallbackApClients()
{
    return apActive ? WiFi.softAPgetStationNum() : 0;
}

void stopFallbackAP()
{
    if (!apActive) return;

    outputInfo("WIFI", "Fallback AP wordt gestopt.");

    // Het fallback-AP is niet meer nodig.
    WiFi.softAPdisconnect(true);
    apActive = false;

    // Alleen terug naar STA als er een verbinding is om te behouden.
    if (WiFi.status() == WL_CONNECTED) WiFi.mode(WIFI_STA);
}
