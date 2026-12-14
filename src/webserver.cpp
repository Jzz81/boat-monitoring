/*
simple webserver for config, status and debug.
*/
#include "webserver.h"
#include "config.h"
#include <Arduino.h>
#include <WebServer.h>
#include <esp_system.h>
#include <LittleFS.h>
#include "output.h"
#include "network.h"
#include "diagnostics.h"

WebServer server(80);
DataPoint currentData;
bool currentDataValid = false;
webserverMode serverMode = webserverMode::MODE_UNKNOWN;

void stopWebserver()
{
    outputInfo("WEBSERVER","Stopping server.");
    server.stop();
}

void handleRoot()
{
    if (serverMode == webserverMode::MODE_FALLBACK)
    {
        handleWifiSetupPage();
        return;
    }
    String html;

    html += "<!DOCTYPE html>";
    html += "<html lang='nl'>";

    html += "<head>";
    html += "<meta charset='UTF-8'>";
    html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
    html += "<title>Boat Monitor</title>";

    html += "<style>";
    html += "body {";
    html += "  font-family: Arial, sans-serif;";
    html += "  background: #f4f6f8;";
    html += "  color: #222;";
    html += "  margin: 0;";
    html += "  padding: 20px;";
    html += "}";

    html += ".container {";
    html += "  max-width: 700px;";
    html += "  margin: auto;";
    html += "}";

    html += "h1 {";
    html += "  margin-bottom: 25px;";
    html += "}";

    html += ".card {";
    html += "  background: white;";
    html += "  padding: 20px;";
    html += "  margin-bottom: 20px;";
    html += "  border-radius: 10px;";
    html += "  box-shadow: 0 2px 8px rgba(0,0,0,0.08);";
    html += "}";

    html += ".card h2 {";
    html += "  margin-top: 0;";
    html += "  font-size: 20px;";
    html += "}";

    html += ".row {";
    html += "  display: flex;";
    html += "  justify-content: space-between;";
    html += "  gap: 20px;";
    html += "  padding: 8px 0;";
    html += "  border-bottom: 1px solid #eee;";
    html += "}";

    html += ".row:last-child {";
    html += "  border-bottom: none;";
    html += "}";

    html += ".label {";
    html += "  color: #666;";
    html += "}";

    html += ".grid {";
    html += "  display: grid;";
    html += "  grid-template-columns: repeat(auto-fit, minmax(240px, 1fr));";
    html += "  gap: 20px;";
    html += "  margin-bottom: 20px;";
    html += "}";

    html += ".grid .card { margin-bottom: 0; }";

    html += ".hero {";
    html += "  font-size: 48px;";
    html += "  font-weight: 600;";
    html += "  line-height: 1.1;";
    html += "  margin: 4px 0 12px;";
    html += "}";

    html += ".hero .unit {";
    html += "  font-size: 22px;";
    html += "  font-weight: 500;";
    html += "  color: #666;";
    html += "  margin-left: 4px;";
    html += "}";

    html += ".meter {";
    html += "  height: 10px;";
    html += "  border-radius: 5px;";
    html += "  background: #bbdefb;";   // lichtere stap van dezelfde hue als de vulling
    html += "  overflow: hidden;";
    html += "}";

    html += ".meter span {";
    html += "  display: block;";
    html += "  height: 100%;";
    html += "  width: 0;";
    html += "  background: #1976d2;";
    html += "  transition: width .4s;";
    html += "}";

    html += ".nav a { margin-right: 16px; }";

    html += ".value {";
    html += "  font-weight: bold;";
    html += "  text-align: right;";
    html += "  word-break: break-word;";
    html += "}";
    
    html += "</style>";
    html += "</head>";

    html += "<script>";
    html += "async function updateData() {";
    html += "  try {";
    html += "    const response = await fetch('/api/data');";
    html += "    if (!response.ok) return;";
    html += "    const data = await response.json();";

    // null (sensor niet beschikbaar) netjes als '--' tonen i.p.v. een TypeError
    html += "    const fmt = (v, d, unit) => (typeof v === 'number' ? v.toFixed(d) + unit : '--');";

    html += "    const set = (id, v, d, unit) => {";
    html += "      const el = document.getElementById(id);";
    html += "      if (el) el.textContent = fmt(v, d, unit);";
    html += "    };";

    html += "    set('temperature_inside',   data.temperature_inside,   1, ' °C');";
    html += "    set('humidity_inside',      data.humidity_inside,      1, ' %');";
    html += "    set('dewpoint_inside',      data.dewpoint_inside,      1, ' °C');";
    html += "    set('abs_humidity_inside',  data.abs_humidity_inside,  1, ' g/m³');";
    html += "    set('temperature_outside',  data.temperature_outside,  1, ' °C');";
    html += "    set('humidity_outside',     data.humidity_outside,     1, ' %');";
    html += "    set('dewpoint_outside',     data.dewpoint_outside,     1, ' °C');";
    html += "    set('abs_humidity_outside', data.abs_humidity_outside, 1, ' g/m³');";
    
    html += "    document.getElementById('temperature_outside').textContent = data.temperature_outside.toFixed(1) + ' °C';";
    html += "    document.getElementById('humidity_outside').textContent = data.humidity_outside.toFixed(1) + ' %';";
    
    html += "    set('battery_voltage', data.battery_voltage, 2, ' V');";
    html += "    set('battery_soc',     data.battery_soc,     0, '');";

    html += "    const bar = document.getElementById('soc_bar');";
    html += "    if (bar) bar.style.width =";
    html += "      (typeof data.battery_soc === 'number'";
    html += "        ? Math.max(0, Math.min(100, data.battery_soc)) : 0) + '%';";
    html += "    document.getElementById('wifi_ssid').textContent = data.wifi_ssid;";
    html += "    document.getElementById('wifi_rssi').textContent = data.wifi_rssi + ' dBm';";
    html += "    document.getElementById('wifi_ip').textContent = data.wifi_ip;";
    html += "    document.getElementById('wifi_mac').textContent = data.wifi_mac;";

    html += "  } catch (error) {";
    html += "    console.error('Geen data beschikbaar', error);";
    html += "  }";
    html += "}";
    html += "updateData();";
    html += "setInterval(updateData, 2000);";
    html += "</script>";

    html += "<body>";
    html += "<div class='container'>";

    html += "<h1>Boat Monitor</h1>";

    html += "<p class='nav'>";
    html += "<a href='/settings'>⚙ Instellingen</a>";
    html += "<a href='/connections'>Verbindingen</a>";
    html += "<a href='/log'>Log</a>";
    html += "</p>";

    // Accu: één ratio tegen een limiet, dus een meter met de laadtoestand
    // als leidend getal.
    html += "<div class='card'>";
    html += "<h2>Accu</h2>";
    html += "<div class='label'>Laadtoestand</div>";
    html += "<div class='hero'><span id='battery_soc'>--</span>";
    html += "<span class='unit'>%</span></div>";
    html += "<div class='meter'><span id='soc_bar'></span></div>";
    html += "<div class='row' style='margin-top:12px'>";
    html += "<div class='label'>Spanning</div>";
    html += "<div class='value'><span id='battery_voltage'>--</span></div>";
    html += "</div>";
    html += "</div>";

    // Binnen en buiten naast elkaar; op een telefoon vallen ze onder elkaar.
    html += "<div class='grid'>";

    const char* groups[2][2] = { {"Binnen", "inside"}, {"Buiten", "outside"} };

    for (int g = 0; g < 2; g++)
    {
        html += "<div class='card'>";
        html += "<h2>";
        html += groups[g][0];
        html += "</h2>";

        const char* rows[4][2] = {
            {"Temperatuur",          "temperature_"},
            {"Luchtvochtigheid",     "humidity_"},
            {"Dauwpunt",             "dewpoint_"},
            {"Absolute vochtigheid", "abs_humidity_"}
        };

        for (int r = 0; r < 4; r++)
        {
            html += "<div class='row'>";
            html += "<div class='label'>";
            html += rows[r][0];
            html += "</div>";
            html += "<div class='value'><span id='";
            html += rows[r][1];
            html += groups[g][1];
            html += "'>--</span></div>";
            html += "</div>";
        }

        html += "</div>";
    }

    html += "</div>";
    // System
    html += "<div class='card'>";
    html += "<h2>Systeem</h2>";

    html += "<div class='row'>";
    html += "<div class='label'>Mode</div>";
    html += "<div class='value'>";
    html += (currentSystemMode == MODE_ONLINE ? "ONLINE" : "OFFLINE");
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Device name</div>";
    html += "<div class='value'>";
    html += config.deviceName;
    html += "</div>";
    html += "</div>";

    html += "</div>";

    html += "<div class='card'>";
    html += "<h2>System Status</h2>";

    html += "<div class='row'>";
    html += "<div class='label'>RAM gebruikt</div>";
    html += "<div class='value'>";

    uint32_t totalHeap = ESP.getHeapSize();
    uint32_t freeHeap = ESP.getFreeHeap();
    uint32_t usedHeap = totalHeap - freeHeap;

    html += String(usedHeap / 1024);
    html += " KB / ";
    html += String(totalHeap / 1024);
    html += " KB";

    html += "</div>";
    html += "</div>";
    html += "<div class='row'>";
    html += "<div class='label'>Flash storage gebruikt</div>";
    html += "<div class='value'>";

    size_t totalBytes = LittleFS.totalBytes();
    size_t usedBytes = LittleFS.usedBytes();

    html += String(usedBytes / 1024);
    html += " KB / ";
    html += String(totalBytes / 1024);
    html += " KB";

    if (totalBytes > 0)
    {
        html += " (";
        html += String((usedBytes * 100) / totalBytes);
        html += "%)";
    }

    html += "</div>";
    html += "</div>";
    html += "</div>";


    // WiFi
    html += "<div class='card'>";
    html += "<h2>WiFi</h2>";

    html += "<div class='row'>";
    html += "<div class='label'>Wifi connected to SSID</div>";
    html += "<div class='value'>";
    html += "<span id='wifi_ssid'>--</span>";
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Wifi RSSI</div>";
    html += "<div class='value'>";
    html += "<span id='wifi_rssi'>--</span>";
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>IP address</div>";
    html += "<div class='value'>";
    html += "<span id='wifi_ip'>--</span>";
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Wifi MAC address</div>";
    html += "<div class='value'>";
    html += "<span id='wifi_mac'>--</span>";
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Offline SSID</div>";
    html += "<div class='value'>";
    html += config.offlineWifiSsid;
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Offline password</div>";
    html += "<div class='value'>********</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Online SSID</div>";
    html += "<div class='value'>";
    html += config.onlineWifiSsid;
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Online password</div>";
    html += "<div class='value'>********</div>";
    html += "</div>";

    html += "</div>";

    // InfluxDB
    html += "<div class='card'>";
    html += "<h2>InfluxDB</h2>";

    html += "<div class='row'>";
    html += "<div class='label'>Server</div>";
    html += "<div class='value'>";
    html += config.influxServer;
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Organization</div>";
    html += "<div class='value'>";
    html += config.influxOrg;
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Bucket</div>";
    html += "<div class='value'>";
    html += config.influxBucket;
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Token</div>";
    html += "<div class='value'>********</div>";
    html += "</div>";

    html += "</div>";

    // Cloudflare Access
    html += "<div class='card'>";
    html += "<h2>Cloudflare Access</h2>";

    html += "<div class='row'>";
    html += "<div class='label'>Client ID</div>";
    html += "<div class='value'>";
    html += config.cloudflareClientId.substring(0, 8);
    html += "********";
    html += "</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Client Secret</div>";
    html += "<div class='value'>********</div>";
    html += "</div>";

    html += "</div>";

// Intervals
    html += "<div class='card'>";
    html += "<h2>Meetintervallen</h2>";

    html += "<div class='row'>";
    html += "<div class='label'>Offline</div>";
    html += "<div class='value'>";
    html += String(config.offline_measurement_interval_seconds);
    html += " seconden</div>";
    html += "</div>";

    html += "<div class='row'>";
    html += "<div class='label'>Online</div>";
    html += "<div class='value'>";
    html += String(config.online_measurement_interval_seconds);
    html += " seconden</div>";
    html += "</div>";

    html += "</div>";

    html += "</div>";
    html += "</body>";
    html += "</html>";

    server.send(200, "text/html", html);
}

void initWebServer()
{
    server.on("/", handleRoot);
    server.on("/api/data", handleData);
    server.on("/settings", handleSettings);
    server.on("/save-settings", HTTP_POST, handleSaveSettings);
    server.on("/clear-measurements", HTTP_POST, handleClearMeasurements);
    server.on("/api/wifi-status", handleWifiStatus);
    server.on("/connections", handleConnectionsPage);
    server.on("/api/test-status", handleTestStatus);
    server.on("/test-wifi-online",  HTTP_POST, [](){ startWifiTest(true);  server.send(204, "text/plain", ""); });
    server.on("/test-wifi-offline", HTTP_POST, [](){ startWifiTest(false); server.send(204, "text/plain", ""); });
    server.on("/test-influx",       HTTP_POST, [](){ startInfluxTest();    server.send(204, "text/plain", ""); });
    server.on("/force-upload",      HTTP_POST, [](){ startForcedUpload();  server.send(204, "text/plain", ""); });
    server.on("/log", handleLogPage);
    server.on("/api/log", handleLogData);
    server.on("/wifi-scan", HTTP_GET, handleWifiScan);

    server.begin();

    outputInfo("WEBSERVER", "Webserver gestart.");
}

void setCurrentData(const DataPoint& data)
{
    currentData = data;
    currentDataValid = true;
}

void handleWebServer()
{
    server.handleClient();
}

void handleWifiScan()
{
    String json = scanWifiJson();

    server.send(200, "application/json", json);
}
// Schrijft een numeriek JSON-veld. NaN en inf bestaan niet in JSON en zouden
// de hele response onparseerbaar maken, dus die worden null.
static void addJsonNumber(String& json, const char* name, float value, int decimals)
{
    if (json.length() > 1) json += ',';   // json begint als "{"

    json += '"';
    json += name;
    json += "\":";

    if (isnan(value) || isinf(value)) json += "null";
    else                              json += String(value, decimals);
}

void handleData()
{
    if (!currentDataValid)
    {
        server.send(503, "application/json",
                    "{\"error\":\"No measurement available\"}");
        return;
    }

    String json = "{";

    addJsonNumber(json, "temperature_inside",  currentData.temperature_inside,  1);
    addJsonNumber(json, "humidity_inside",     currentData.humidity_inside,     1);
    addJsonNumber(json, "dewpoint_inside",     currentData.dewpoint_inside,     1);
    addJsonNumber(json, "abs_humidity_inside", currentData.abs_humidity_inside, 1);
    addJsonNumber(json, "temperature_outside", currentData.temperature_outside, 1);
    addJsonNumber(json, "humidity_outside",    currentData.humidity_outside,    1);
    addJsonNumber(json, "dewpoint_outside",     currentData.dewpoint_outside,     1);
    addJsonNumber(json, "abs_humidity_outside", currentData.abs_humidity_outside, 1);
    addJsonNumber(json, "battery_voltage",     currentData.battery_voltage,     2);
    addJsonNumber(json, "battery_soc",         currentData.battery_soc,         1);

    json += ",\"wifi_ssid\":\"";
    json += WiFi.SSID();
    json += "\"";

    json += ",\"wifi_rssi\":";
    json += String(WiFi.RSSI());

    json += ",\"wifi_ip\":\"";
    json += WiFi.localIP().toString();
    json += "\"";

    json += ",\"wifi_mac\":\"";
    json += WiFi.macAddress();
    json += "\"";

    json += "}";

    server.send(200, "application/json", json);
}

void handleSettings()
{
    String html;

    html += "<!DOCTYPE html>";
    html += "<html lang='nl'>";

    html += "<head>";
    html += "<meta charset='UTF-8'>";
    html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
    html += "<title>Boat Monitor - Settings</title>";

    html += "<style>";

    html += "body {";
    html += "  font-family: Arial, sans-serif;";
    html += "  background: #f4f6f8;";
    html += "  color: #222;";
    html += "  margin: 0;";
    html += "  padding: 20px;";
    html += "}";

    html += ".container {";
    html += "  max-width: 700px;";
    html += "  margin: auto;";
    html += "}";

    html += ".card {";
    html += "  background: white;";
    html += "  padding: 20px;";
    html += "  margin-bottom: 20px;";
    html += "  border-radius: 10px;";
    html += "  box-shadow: 0 2px 8px rgba(0,0,0,0.08);";
    html += "}";

    html += ".card h2 {";
    html += "  margin-top: 0;";
    html += "  font-size: 20px;";
    html += "}";

    html += "label {";
    html += "  display: block;";
    html += "  margin-top: 15px;";
    html += "  margin-bottom: 5px;";
    html += "  color: #666;";
    html += "}";

    html += "input {";
    html += "  width: 100%;";
    html += "  box-sizing: border-box;";
    html += "  padding: 10px;";
    html += "  border: 1px solid #ccc;";
    html += "  border-radius: 5px;";
    html += "  font-size: 16px;";
    html += "}";

    html += "button {";
    html += "  margin-top: 20px;";
    html += "  padding: 10px 20px;";
    html += "  border: none;";
    html += "  border-radius: 5px;";
    html += "  background: #1976d2;";
    html += "  color: white;";
    html += "  font-size: 16px;";
    html += "}";

    html += ".toggle {";
    html += "  display: flex;";
    html += "  align-items: center;";
    html += "  gap: 8px;";
    html += "  color: #666;";
    html += "  margin: 0;";
    html += "}";

    html += ".toggle input {";
    html += "  width: auto;";
    html += "}";

    html += "button.danger {";
    html += "  background: #c62828;";
    html += "}";

    html += ".danger-card {";
    html += "  border: 1px solid #f0c0c0;";
    html += "}";

    html += ".danger-card p {";
    html += "  color: #666;";
    html += "  font-size: 14px;";
    html += "  margin: 0;";
    html += "}";

    html += "a {";
    html += "  color: #1976d2;";
    html += "  text-decoration: none;";
    html += "}";

    html += "</style>";
    html += "</head>";

    html += "<body>";
    html += "<div class='container'>";

    html += "<h1>Settings</h1>";

    html += "<p><a href='/'>← Back to dashboard</a></p>";

    html += "<p><a href='/connections'>Verbindingen testen</a></p>";

    html += "<div class='card'>";
    html += "<label class='toggle'>";
    html += "<input type='checkbox' id='showpw'> Wachtwoorden tonen";
    html += "</label>";
    html += "</div>";

    html += "<form method='POST' action='/save-settings'>";

    // System
    html += "<div class='card'>";
    html += "<h2>System</h2>";

    html += "<label>Device name</label>";
    html += "<input type='text' name='device_name' value='";
    html += config.deviceName;
    html += "'>";

    html += "</div>";

    // WiFi
    html += "<div class='card'>";
    html += "<h2>WiFi</h2>";

    html += "<label>Beschikbare WiFi-netwerken</label>";

    html += "<div style='display:flex; gap:10px;'>";
    html += "  <select id='wifi-list' style='flex:1; padding:10px;'>";
    html += "    <option value=''>Scan om netwerken te zoeken...</option>";
    html += "  </select>";

    html += "  <button type='button' onclick='scanWifi()' ";
    html += "    style='margin-top:0;'>Scan</button>";
    html += "</div>";

    html += "<p id='wifi-status' style='font-size:14px;color:#666;'>";
    html += "Klik op Scan om netwerken te zoeken.";
    html += "</p>";

    html += "<label>Offline SSID</label>";
    html += "<input type='text' id = 'offline-ssid' name='offline_wifi_ssid' value='";
    html += config.offlineWifiSsid;
    html += "'>";

    html += "<label>Offline password</label>";
    html += "<input type='password' class='pw' name='offline_wifi_password' value='";
    html += config.offlineWifiPassword;
    html += "'>";

    html += "<label>Online SSID</label>";
    html += "<input type='text' name='online_wifi_ssid' value='";
    html += config.onlineWifiSsid;
    html += "'>";

    html += "<label>Online password</label>";
    html += "<input type='password' class='pw' name='online_wifi_password' value='";
    html += config.onlineWifiPassword;
    html += "'>";

    html += "</div>";

    // InfluxDB
    html += "<div class='card'>";
    html += "<h2>InfluxDB</h2>";

    html += "<label>Server</label>";
    html += "<input type='text' name='influx_server' value='";
    html += config.influxServer;
    html += "'>";

    html += "<label>Organization</label>";
    html += "<input type='text' name='influx_org' value='";
    html += config.influxOrg;
    html += "'>";

    html += "<label>Bucket</label>";
    html += "<input type='text' name='influx_bucket' value='";
    html += config.influxBucket;
    html += "'>";

    html += "<label>Token</label>";
    html += "<input type='password' class='pw' name='influx_token' value='";
    html += config.influxToken;
    html += "'>";

    html += "</div>";

    // Cloudflare
    html += "<div class='card'>";
    html += "<h2>Cloudflare Access</h2>";

    html += "<label>Client ID</label>";
    html += "<input type='text' name='cloudflare_client_id' value='";
    html += config.cloudflareClientId;
    html += "'>";

    html += "<label>Client Secret</label>";
    html += "<input type='password' class='pw' name='cloudflare_client_secret' value='";
    html += config.cloudflareClientSecret;
    html += "'>";

    html += "</div>";

    // Intervals
    html += "<div class='card'>";
    html += "<h2>Measurement intervals</h2>";

    html += "<label>Offline interval (seconds)</label>";
    html += "<input type='number' name='offline_measurement_interval_seconds' value='";
    html += String(config.offline_measurement_interval_seconds);
    html += "' min='1'>";

    html += "<label>Online interval (seconds)</label>";
    html += "<input type='number' name='online_measurement_interval_seconds' value='";
    html += String(config.online_measurement_interval_seconds);
    html += "' min='1'>";

    html += "</div>";

    html += "<button type='submit'>Save settings</button>";
    html += "</form>";

    // Eigen formulier: een tweede submit-knop binnen het settings-formulier
    // zou de instellingen opslaan, en geneste forms zijn niet toegestaan.
    html += "<div class='card danger-card'>";
    html += "<h2>Opgeslagen metingen</h2>";

    html += "<p>Verwijdert measurements.bin, inclusief metingen die nog niet "
            "geupload zijn. Metingen die nog in RTC-geheugen staan blijven "
            "bewaard.</p>";

    html += "<form method='POST' action='/clear-measurements' "
            "onsubmit=\"return confirm('Alle opgeslagen metingen verwijderen? "
            "Niet-geuploade metingen gaan verloren.');\">";
    html += "<button type='submit' class='danger'>Wis opgeslagen metingen</button>";
    html += "</form>";

    html += "</div>";

    html += "</div>";

    html += R"rawliteral(
    <script>
    // Wachtwoordvelden zichtbaar maken. Ze houden class 'pw': een selector op
    // type=password zou ze na het omschakelen niet meer vinden.
    document.getElementById('showpw').addEventListener('change', function (e) {
        document.querySelectorAll('input.pw').forEach(function (i) {
            i.type = e.target.checked ? 'text' : 'password';
        });
    });

    async function scanWifi() {
        const list = document.getElementById('wifi-list');
        const status = document.getElementById('wifi-status');

        list.disabled = true;
        list.replaceChildren(new Option('Bezig met scannen...', ''));
        status.textContent = 'WiFi-netwerken zoeken...';

        try {
            // De eerste aanvraag start de scan.
            // Volgende aanvragen controleren de voortgang.
            let data;

            while (true) {
                const response = await fetch('/wifi-scan', {
                    cache: 'no-store'
                });

                if (!response.ok) {
                    throw new Error('WiFi-scan mislukt');
                }

                data = await response.json();

                if (data.status === 'done') break;

                if (data.status !== 'scanning') {
                    throw new Error(data.error || 'Onbekende fout');
                }

                await new Promise(resolve => setTimeout(resolve, 500));
            }

            list.replaceChildren(
                new Option('Kies een netwerk...', '')
            );

            // Sterkste signaal eerst.
            data.networks.sort((a, b) => b.rssi - a.rssi);

            for (const network of data.networks) {
                if (!network.ssid) continue;

                const option = new Option(
                    `${network.ssid} (${network.rssi} dBm) ${
                        network.secure ? '🔒' : '(open)'
                    }`,
                    network.ssid
                );

                list.add(option);
            }

            status.textContent = data.networks.length
                ? `${data.networks.length} netwerken gevonden.`
                : 'Geen netwerken gevonden. Vul de SSID handmatig in.';

        } catch (error) {
            status.textContent = error.message;
        } finally {
            list.disabled = false;
        }
    }

    document.getElementById('wifi-list').addEventListener(
        'change',
        function () {
            if (this.value) {
                document.getElementById('offline-ssid').value =
                    this.value;
            }
        }
    );
    </script>
    )rawliteral";
    html += "</body>";
    html += "</html>";

    server.send(200, "text/html", html);
}

void handleTestStatus()
{
    server.send(200, "application/json", diagnosticsJson());
}

void handleConnectionsPage()
{
    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="nl">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Boat Monitor - Verbindingen</title>
<style>
* { box-sizing: border-box; }
body { font-family: Arial, sans-serif; background:#f4f6f8; color:#222; margin:0; padding:20px; }
.container { max-width:700px; margin:auto; }
.card { background:#fff; padding:20px; margin-bottom:20px; border-radius:10px;
        box-shadow:0 2px 8px rgba(0,0,0,.08); }
.card h2 { margin-top:0; font-size:20px; }
p { color:#555; }
button { padding:10px 20px; margin-right:10px; margin-top:10px; border:none;
         border-radius:5px; background:#1976d2; color:#fff; font-size:16px; }
button:disabled { background:#9e9e9e; }
a { color:#1976d2; text-decoration:none; }
.note { background:#fff8e1; border:1px solid #ffe08a; padding:12px;
        border-radius:6px; font-size:14px; color:#6b5500; }
#result { margin-top:15px; padding:12px; border-radius:6px; background:#f0f0f0;
          font-size:15px; white-space:pre-wrap; }
.passed { background:#e6f4ea !important; color:#1b5e20; }
.failed { background:#fdecea !important; color:#b71c1c; }
.running { background:#e3f2fd !important; color:#0d47a1; }
</style>
</head>
<body>
<div class="container">
<h1>Verbindingen testen</h1>
<p><a href="/">&larr; Terug naar dashboard</a> &nbsp; <a href="/settings">Instellingen</a></p>

<div class="card">
<h2>WiFi</h2>
<p class="note">Een wifi-test schakelt de radio om naar het te testen netwerk.
Bedien je dit apparaat via wifi, dan valt de verbinding tijdens de test weg.
Deze pagina blijft het zelf proberen en toont het resultaat zodra het apparaat
weer bereikbaar is. Daarna wordt de oorspronkelijke verbinding hersteld.</p>
<button onclick="runTest('/test-wifi-online')">Test online wifi</button>
<button onclick="runTest('/test-wifi-offline')">Test offline wifi</button>
</div>

<div class="card">
<h2>InfluxDB</h2>
<p>Schrijft één testpunt via dezelfde route als een echte upload: zelfde
server, org, bucket, token en Cloudflare-headers. De meting heet
<b>boat_selftest</b>, dus hij staat los van je echte data. Vereist een
werkende wifi-verbinding en een gesynchroniseerde klok.</p>
<button onclick="runTest('/test-influx')">Test InfluxDB-upload</button>
</div>

<div class="card">
<h2>Wachtrij legen</h2>
<p>Verstuurt alle opgeslagen metingen die nog niet in InfluxDB staan, in
batches achter elkaar door tot de wachtrij leeg is. Normaal gebeurt dat
vanzelf bij elke flush; dit is bedoeld om vóór een firmware-update alles
alsnog weg te krijgen.</p>
<p class="note">Bij een firmware-update die het opslagformaat wijzigt wordt
<b>measurements.bin</b> verwijderd. Metingen die dan nog niet geupload zijn,
zijn weg. Draai dit eerst.</p>
<button onclick="runTest('/force-upload')">Upload nu alles</button>
</div>

<div class="card">
<h2>Resultaat</h2>
<div id="result">Nog geen test uitgevoerd.</div>
</div>
</div>

<script>
function setButtons(disabled) {
    document.querySelectorAll('button').forEach(b => b.disabled = disabled);
}

function render(d) {
    const el = document.getElementById('result');
    el.className = d.state;

    if (d.state === 'idle') { el.textContent = 'Nog geen test uitgevoerd.'; return; }

    const label = { running: 'bezig', passed: 'geslaagd', failed: 'mislukt' }[d.state];
    el.textContent = d.name + ': ' + label + '\n' + d.message;
}

async function poll() {
    try {
        const r = await fetch('/api/test-status', { cache: 'no-store' });
        const d = await r.json();
        render(d);

        if (d.state === 'running') { setTimeout(poll, 1000); return; }
        setButtons(false);
    } catch (e) {
        // Apparaat tijdelijk onbereikbaar tijdens een wifi-test: blijven proberen.
        document.getElementById('result').textContent =
            'Apparaat even niet bereikbaar, test loopt nog...';
        setTimeout(poll, 2000);
    }
}

async function runTest(path) {
    setButtons(true);
    document.getElementById('result').className = 'running';
    document.getElementById('result').textContent = 'Test gestart...';

    try { await fetch(path, { method: 'POST' }); } catch (e) { /* mag wegvallen */ }
    setTimeout(poll, 500);
}

poll();
</script>
</body>
</html>
)rawliteral";

    server.send(200, "text/html", html);
}

void handleWifiStatus()
{
    String json = "{\"state\":\"";

    if (WiFi.status() == WL_CONNECTED)  json += "connected";
    else if (connectAttemptRunning())   json += "connecting";
    else                                json += "failed";

    json += "\",\"ssid\":\"";
    json += WiFi.SSID();
    json += "\",\"ip\":\"";
    json += WiFi.localIP().toString();
    json += "\"}";

    server.send(200, "application/json", json);
}

// Pagina die de lopende verbindingspoging volgt. Nodig omdat het verbinden
// niet meer blokkeert: de gebruiker moet kunnen zien hoe het afloopt, en het
// fallback-AP blijft ondertussen in de lucht.
static String wifiConnectingPage()
{
    String html;

    html += "<!DOCTYPE html><html lang='nl'><head><meta charset='UTF-8'>";
    html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
    html += "<title>Verbinden...</title><style>";
    html += "body{font-family:Arial,sans-serif;background:#f4f6f8;color:#222;padding:20px}";
    html += ".card{background:#fff;max-width:520px;margin:auto;padding:20px;";
    html += "border-radius:10px;box-shadow:0 2px 8px rgba(0,0,0,.08)}";
    html += "a{color:#1976d2}";
    html += "</style></head><body><div class='card'>";
    html += "<h2>Verbinden met het netwerk</h2>";
    html += "<p id='status'>Bezig met verbinden...</p>";
    html += "<p id='detail'></p></div><script>";
    html += "async function poll(){try{";
    html += "const r=await fetch('/api/wifi-status');const d=await r.json();";
    html += "const s=document.getElementById('status'),t=document.getElementById('detail');";
    html += "if(d.state==='connected'){";
    html += "s.textContent='Verbonden met '+d.ssid+'.';";
    html += "t.innerHTML='Het apparaat is nu bereikbaar op <b>http://'+d.ip+'</b><br>";
    html += "Dit setup-netwerk sluit zo vanzelf; verbind daarna weer met je gewone wifi.';";
    html += "return;}";
    html += "if(d.state==='failed'){";
    html += "s.textContent='Verbinden mislukt.';";
    html += "t.innerHTML=\"Controleer de gegevens en <a href='/'>probeer het opnieuw</a>.\";";
    html += "return;}";
    html += "setTimeout(poll,1000);";
    html += "}catch(e){setTimeout(poll,2000);}}";
    html += "poll();</script></body></html>";

    return html;
}

void handleSaveSettings()
{
    const bool fallback =
        serverMode == webserverMode::MODE_FALLBACK;

    // Alleen velden aanpassen die in het formulier aanwezig zijn.
    if (server.hasArg("device_name"))
        config.deviceName = server.arg("device_name");

    if (server.hasArg("offline_wifi_ssid"))
        config.offlineWifiSsid = server.arg("offline_wifi_ssid");

    if (server.hasArg("offline_wifi_password"))
        config.offlineWifiPassword = server.arg("offline_wifi_password");

    if (server.hasArg("online_wifi_ssid"))
        config.onlineWifiSsid = server.arg("online_wifi_ssid");

    if (server.hasArg("online_wifi_password"))
        config.onlineWifiPassword = server.arg("online_wifi_password");

    if (server.hasArg("influx_server"))
        config.influxServer = server.arg("influx_server");

    if (server.hasArg("influx_org"))
        config.influxOrg = server.arg("influx_org");

    if (server.hasArg("influx_bucket"))
        config.influxBucket = server.arg("influx_bucket");

    if (server.hasArg("influx_token"))
        config.influxToken = server.arg("influx_token");

    if (server.hasArg("cloudflare_client_id"))
        config.cloudflareClientId = server.arg("cloudflare_client_id");

    if (server.hasArg("cloudflare_client_secret"))
        config.cloudflareClientSecret =
            server.arg("cloudflare_client_secret");

    if (server.hasArg("offline_measurement_interval_seconds"))
        config.offline_measurement_interval_seconds =
            server.arg("offline_measurement_interval_seconds").toInt();

    if (server.hasArg("online_measurement_interval_seconds"))
        config.online_measurement_interval_seconds =
            server.arg("online_measurement_interval_seconds").toInt();

    if (!saveConfig()) {
        server.send(
            500,
            "text/plain; charset=utf-8",
            "Instellingen opslaan mislukt."
        );
        return;
    }

    // In de normale modus gedragen we ons zoals voorheen.
    if (!fallback) {
        server.sendHeader("Location", "/settings");
        server.send(303, "text/plain", "");
        return;
    }

    // In fallbackmodus: de poging starten en meteen antwoorden. Niet wachten
    // op het resultaat -- dat zou de webserver blokkeren en het AP waar de
    // gebruiker op zit onbereikbaar maken. handleNetwork() handelt de afloop
    // af en bouwt het AP daarna netjes af.
    startConnectAttempt(config.onlineWifiSsid, config.onlineWifiPassword, true);

    server.send(200, "text/html", wifiConnectingPage());
}

void handleClearMeasurements()
{
    outputWarning("WEBSERVER", "Clear measurements aangevraagd via webinterface");

    if (!clearMeasurements())
    {
        server.send(500, "text/plain", "Could not clear measurements.");
        return;
    }

    server.sendHeader("Location", "/settings");
    server.send(303, "text/plain", "");
}

// Escapet één logregel voor gebruik als JSON-string
static String jsonEscape(const String& s)
{
  String out;
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++)
  {
    char c = s[i];
    switch (c)
    {
      case '\\': out += "\\\\"; break;
      case '"':  out += "\\\""; break;
      default:
        if ((uint8_t)c < 0x20) out += ' ';   // control-tekens (tab, \r, ...) vervangen
        else out += c;
    }
  }
  return out;
}

void handleLogData()
{
  size_t maxLines = 50;
  if (server.hasArg("limit"))
  {
    int requested = server.arg("limit").toInt();
    if (requested > 0)
      maxLines = constrain(requested, 1, 500);
  }

  const bool problemsOnly = (server.arg("level") == "problems");
  const char* path = problemsOnly ? "/problems.txt" : "/log.txt";

  // Chunked antwoord: geen vooraf bekende lengte nodig
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent("{\"entries\":[");

  File file = LittleFS.open(path, "r");
  if (file)
  {
    // Pass 1: niet-lege regels tellen
    size_t total = 0;
    while (file.available())
    {
      String line = file.readStringUntil('\n');
      line.trim();
      if (line.length() > 0) total++;
    }

    const size_t skip = (total > maxLines) ? (total - maxLines) : 0;

    // Pass 2: oudste regels overslaan, rest in blokken versturen
    file.seek(0);
    size_t index = 0;
    size_t sent = 0;
    String chunk;
    chunk.reserve(1100);

    while (file.available() && sent < maxLines)
    {
      String line = file.readStringUntil('\n');
      line.trim();
      if (line.length() == 0) continue;
      if (index++ < skip) continue;

      if (sent > 0) chunk += ',';
      chunk += '"';
      chunk += jsonEscape(line);
      chunk += '"';
      sent++;

      if (chunk.length() >= 1024)
      {
        server.sendContent(chunk);
        chunk = "";
      }
    }
    if (chunk.length() > 0) server.sendContent(chunk);

    file.close();
  }

  server.sendContent("]}");
  server.sendContent("");   // sluit het chunked antwoord af
}

void handleLogPage()
{
  const char html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="nl">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Systeemlog</title>
<style>
body { font-family: sans-serif; margin: 20px; }
.controls { display:flex; gap:10px; align-items:center; flex-wrap:wrap; }
button, select { padding:8px; }
#log {
    margin-top:15px;
    padding:12px;
    background:#111;
    color:#b8f5b8;
    font:14px monospace;
    white-space:pre-wrap;
    overflow-wrap:anywhere;
}
.entry { padding:4px 0; border-bottom:1px solid #333; }
.time  { color:#8aa; margin-right:8px; }
.lvl   { display:inline-block; min-width:70px; margin-right:8px; font-weight:bold; }
.src   { color:#9cf; margin-right:8px; }
.WARNING .lvl, .WARNING .msg { color:#ffcc66; }
.ERROR   .lvl, .ERROR   .msg { color:#ff7b7b; }
</style>
</head>
<body>
<h2>Systeemlog</h2>

<div class="controls">
    <label for="level">Weergave:</label>
    <select id="level">
        <option value="all" selected>Alles</option>
        <option value="problems">Alleen warnings/errors</option>
    </select>
    <label for="limit">Max. regels:</label>
    <select id="limit">
        <option>25</option>
        <option selected>50</option>
        <option>100</option>
        <option>250</option>
        <option>500</option>
    </select>
    <button onclick="refreshLog()">Refresh</button>
    <span id="status"></span>
</div>

<div id="log">Log wordt geladen...</div>

<script>
// Unix-seconden -> "14-10-2026 15:32:10" in lokale tijd van de browser.
// Kleine waarden (nog geen geldige tijd) tonen we als uptime.
function formatTime(raw) {
    const n = Number(raw);
    if (!isFinite(n)) return raw;
    if (n >= 1e9) {
        return new Date(n * 1000).toLocaleString('nl-NL', {
            day: '2-digit', month: '2-digit', year: 'numeric',
            hour: '2-digit', minute: '2-digit', second: '2-digit'
        });
    }
    const d = Math.floor(n / 86400);
    const h = Math.floor((n % 86400) / 3600);
    const m = Math.floor((n % 3600) / 60);
    const s = n % 60;
    return 'uptime ' + (d ? d + 'd ' : '') + h + 'u ' + m + 'm ' + s + 's';
}

// "timestamp|level|source|message" -> delen (message mag zelf '|' bevatten)
function parseEntry(line) {
    const p = line.split('|');
    if (p.length < 4) return { time: '', level: '', source: '', message: line };
    return { time: p[0], level: p[1], source: p[2], message: p.slice(3).join('|') };
}

async function refreshLog() {
    const status = document.getElementById('status');
    const log = document.getElementById('log');
    const limit = document.getElementById('limit').value;
    const level = document.getElementById('level').value;

    status.textContent = 'Laden...';

    try {
        const response = await fetch('/api/log?limit=' + limit + '&level=' + level);
        if (!response.ok) throw new Error('HTTP ' + response.status);

        const data = await response.json();
        const entries = (data.entries || []).slice().reverse();   // nieuwste eerst
        log.replaceChildren();

        if (entries.length === 0) {
            log.textContent = 'Geen logregels gevonden.';
        } else {
            entries.forEach(line => {
                const e = parseEntry(line);
                const div = document.createElement('div');
                div.className = 'entry ' + e.level;

                const parts = [
                    ['time', e.time ? formatTime(e.time) : ''],
                    ['lvl',  e.level],
                    ['src',  e.source],
                    ['msg',  e.message]
                ];
                parts.forEach(([cls, text]) => {
                    const span = document.createElement('span');
                    span.className = cls;
                    span.textContent = text;
                    div.appendChild(span);
                });
                log.appendChild(div);
            });
        }

        status.textContent = entries.length + ' regels';
    } catch (err) {
        status.textContent = 'Fout bij laden';
    }
}

document.getElementById('limit').addEventListener('change', refreshLog);
document.getElementById('level').addEventListener('change', refreshLog);
refreshLog();
</script>
</body>
</html>
)rawliteral";

  server.send_P(200, "text/html; charset=utf-8", html);
}

void handleWifiSetupPage()
{
    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="nl">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Boat Monitor - WiFi instellen</title>

    <style>
        * { box-sizing: border-box; }

        body {
            font-family: Arial, sans-serif;
            background: #f4f6f8;
            color: #222;
            margin: 0;
            padding: 20px;
        }

        .container {
            max-width: 480px;
            margin: 30px auto;
        }

        .card {
            background: white;
            padding: 24px;
            border-radius: 12px;
            box-shadow: 0 2px 8px rgba(0,0,0,.08);
        }

        h1 { font-size: 24px; margin-top: 0; }
        p { color: #666; line-height: 1.5; }

        label {
            display: block;
            margin: 18px 0 6px;
            font-weight: bold;
        }

        input, select, button {
            width: 100%;
            padding: 12px;
            font-size: 16px;
            border-radius: 6px;
        }

        input, select {
            border: 1px solid #ccc;
            background: white;
        }

        button {
            border: none;
            background: #1976d2;
            color: white;
            cursor: pointer;
            margin-top: 12px;
        }

        button:disabled {
            opacity: .6;
            cursor: wait;
        }

        .secondary {
            background: #546e7a;
        }

        #status {
            font-size: 14px;
            overflow-wrap: anywhere;
        }

        .note {
            font-size: 13px;
            margin-top: 18px;
        }
    </style>
</head>

<body>
<div class="container">
    <div class="card">
        <h1>WiFi instellen</h1>

        <p>
            De Boat Monitor is niet verbonden met een WiFi-netwerk.
            Selecteer je netwerk en vul het wachtwoord in.
        </p>

        <form method="POST" action="/save-settings">
            <label for="networks">Beschikbare netwerken</label>

            <select id="networks">
                <option value="">Scan om netwerken te zoeken...</option>
            </select>

            <button type="button" id="scanButton"
                    class="secondary" onclick="scanWifi()">
                Zoek WiFi-netwerken
            </button>

            <label for="ssid">Netwerknaam (SSID)</label>
            <input id="ssid" name="online_wifi_ssid"
                   type="text" maxlength="32"
                   autocomplete="off" required>

            <label for="password">WiFi-wachtwoord</label>
            <input id="password" name="online_wifi_password"
                   type="password" autocomplete="new-password" class="pw">

            <label style="display:flex;align-items:center;gap:8px;margin-top:10px;color:#666">
                <input type="checkbox" id="showpw" style="width:auto"> Wachtwoord tonen
            </label>

            <button type="submit">Opslaan en verbinden</button>
        </form>

        <p id="status" role="status" aria-live="polite">
            Verbind met het Boat Monitor-configuratienetwerk om te beginnen.
        </p>

        <p class="note">
            Na het opslaan probeert het apparaat verbinding te maken
            met het gekozen netwerk.
        </p>
    </div>
</div>

<script>
document.getElementById('showpw').addEventListener('change', function (e) {
    document.querySelectorAll('input.pw').forEach(function (i) {
        i.type = e.target.checked ? 'text' : 'password';
    });
});

async function scanWifi() {
    const list = document.getElementById('networks');
    const button = document.getElementById('scanButton');
    const status = document.getElementById('status');

    button.disabled = true;
    list.disabled = true;
    status.textContent = 'WiFi-netwerken zoeken...';

    try {
        let data;

        while (true) {
            const response = await fetch('/wifi-scan', {
                cache: 'no-store'
            });

            if (!response.ok) {
                throw new Error('WiFi-scan mislukt.');
            }

            data = await response.json();

            if (data.status === 'done') break;

            if (data.status === 'error') {
                throw new Error(data.message || 'WiFi-scan mislukt.');
            }

            if (data.status !== 'scanning') {
                throw new Error('Onverwacht antwoord van de ESP32.');
            }

            await new Promise(resolve => setTimeout(resolve, 500));
        }

        list.replaceChildren(
            new Option('Selecteer een netwerk...', '')
        );

        data.networks.sort((a, b) => b.rssi - a.rssi);

        for (const network of data.networks) {
            if (!network.ssid) continue;

            const label = network.ssid + ' (' +
                network.rssi + ' dBm)' +
                (network.secure ? ' 🔒' : ' (open)');

            list.add(new Option(label, network.ssid));
        }

        status.textContent = data.networks.length
            ? 'Selecteer een netwerk of voer de SSID handmatig in.'
            : 'Geen netwerken gevonden. Voer de SSID handmatig in.';

    } catch (error) {
        status.textContent = error.message;
    } finally {
        button.disabled = false;
        list.disabled = false;
    }
}

document.getElementById('networks').addEventListener('change', event => {
    if (event.target.value) {
        document.getElementById('ssid').value = event.target.value;
    }
});
</script>
</body>
</html>
)rawliteral";

    server.send(200, "text/html; charset=utf-8", html);
}
