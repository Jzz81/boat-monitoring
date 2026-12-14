#include "influxdb.h"
#include "config.h"

#include <WiFi.h>
#include <HTTPClient.h>

#include "output.h"
#include "bms.h"

constexpr size_t   MAX_UPLOAD_BATCH = 24;
// MIN_VALID_TIMESTAMP komt uit storage.h; één definitie voor het hele project.
constexpr uint32_t MIN_VALID_TS     = MIN_VALID_TIMESTAMP;
constexpr uint32_t MAX_FUTURE_S     = 86400;       // maximaal 1 dag vooruit

int uploadDataPoints(bool fromStart)
{
  size_t    positions[MAX_UPLOAD_BATCH];
  DataPoint dataPoints[MAX_UPLOAD_BATCH];

  // Zonder geldige klok kunnen we geen timestamps beoordelen.
  // Niets uploaden en niets markeren, anders worden goede records weggegooid.
  const uint32_t now = (uint32_t)time(nullptr);
  if (now < MIN_VALID_TS)
  {
    outputWarning("INFLUXDB", "Klok niet geldig, upload overgeslagen");
    return -1;
  }

  size_t position = MEASUREMENTS_HEADER_SIZE;

  if (!fromStart)
  {
    outputInfo("INFLUXDB", "looking for upload candidates...");

    if (findUploadDatapointFilePosition(position) != 0)
    {
      outputInfo("INFLUXDB", "No upload candidates found.");
      return 0;
    }
  }

  size_t count   = 0;   // geldige records in de batch
  size_t skipped = 0;   // records met ongeldige timestamp

  while (count < MAX_UPLOAD_BATCH)
  {
    DataPoint candidate;
    if (!readDataPoint(position, candidate))
      break;

    // Bij een volledige scan staan er ook al geuploade records tussen.
    if (fromStart && candidate.uploaded)
    {
      position += DATA_POINT_SIZE;
      continue;
    }

    const bool validTime =
        candidate.timestamp >= MIN_VALID_TS &&
        candidate.timestamp <= now + MAX_FUTURE_S;

    if (!validTime)
    {
      // Niet versturen, maar wel markeren, anders blijft het eeuwig een kandidaat
      outputWarning("INFLUXDB", "Ongeldige timestamp overgeslagen: " + String(candidate.timestamp));
      markAsUploaded(position);
      skipped++;
    }
    else
    {
      dataPoints[count] = candidate;
      positions[count]  = position;
      count++;
    }

    position += DATA_POINT_SIZE;
  }

  if (skipped > 0)
    outputWarning("INFLUXDB", String(skipped) + " record(s) met ongeldige timestamp overgeslagen");

  outputInfo("INFLUXDB", "Found " + String(count) + " upload candidates.");

  if (count == 0)
    return (int)skipped;   // alleen ongeldige records opgeruimd

  if (!uploadInfluxData(createInfluxMultiLine(dataPoints, count)))
    return -1;

  // Pas nu markeren als uploaded
  for (size_t i = 0; i < count; i++)
  {
    markAsUploaded(positions[i]);
  }

  // Ook de opgeruimde records tellen als voortgang: de aanroeper gebruikt
  // deze waarde om te bepalen of er nog iets te doen is.
  return (int)(count + skipped);
}

bool uploadInfluxData(const String dataString)
{
HTTPClient http;

    String url = config.influxServer + "/api/v2/write?org=" +
                 config.influxOrg +
                 "&bucket=" +
                 config.influxBucket +
                 "&precision=s";
    
    http.setTimeout(5000);          // ms, geldt voor lezen en verbinden
    http.setReuse(false);           // geen keep-alive: je maakt toch maar één request per wake-up
    http.begin(url);

    http.addHeader("Authorization", "Token " + config.influxToken);
    http.addHeader("Content-Type", "text/plain; charset=utf-8");
    http.addHeader("CF-Access-Client-Id",config.cloudflareClientId);
    http.addHeader("CF-Access-Client-Secret",config.cloudflareClientSecret);

    int httpCode = http.POST(dataString);

    outputInfo("INFLUXDB","InfluxDB HTTP status: " + String(httpCode));
    
    if (httpCode >= 300 || httpCode < 0)
    {
        // Alleen bij een fout is er een body met uitleg
        String response = http.getString();
        outputWarning("INFLUXDB", "InfluxDB server response: " + response);
    }

    http.end();

    return httpCode >= 200 && httpCode < 300;
}

bool testInfluxConnection(String& message)
{
    if (WiFi.status() != WL_CONNECTED)
    {
        message = "Geen WiFi-verbinding.";
        return false;
    }

    if (config.influxServer.isEmpty())
    {
        message = "Geen InfluxDB-server geconfigureerd.";
        return false;
    }

    const uint32_t now = (uint32_t)time(nullptr);

    if (now < MIN_VALID_TS)
    {
        message = "Klok niet gesynchroniseerd; een testpunt zou een "
                  "onbruikbare timestamp krijgen.";
        return false;
    }

    String line = "boat_selftest,device=";
    line += config.deviceName;
    line += " value=1i ";
    line += String(now);

    outputInfo("INFLUXDB", "Verbindingstest wordt uitgevoerd...");

    const bool ok = uploadInfluxData(line);

    if (ok)
    {
        message = "Testpunt geschreven naar bucket '" + config.influxBucket +
                  "'. Zoek in InfluxDB op de meting 'boat_selftest'.";
    }
    else
    {
        message = "Schrijven mislukt. Zie het systeemlog voor de HTTP-status "
                  "en het antwoord van de server.";
    }

    return ok;
}

String createInfluxMultiLine(const DataPoint dataPoints[MAX_UPLOAD_BATCH], 
                            const int count)
{
    String lines;
    for (int i = 0; i < count; i++)
    {
        lines += createInfluxLine(dataPoints[i]);
        lines += "\n";
    }
    return lines;
}
static void addFloat(String& fields, const char* name, float v)
{
  if (isnan(v) || isinf(v) || fabsf(v) > 1e6f) return;   // ongeldige waarde: veld weglaten
  if (fields.length()) fields += ',';
  fields += name;
  fields += '=';
  fields += String(v, 2);
}

static void addInt(String& fields, const char* name, uint32_t v)
{
  if (fields.length()) fields += ',';
  fields += name;
  fields += '=';
  fields += String(v);
  fields += 'i';
}

String createInfluxLine(const DataPoint& data)
{
  const JkWarnings w = decodeWarnings(data.bms_warning_bits);
  const JkStatus   s = decodeStatus(data.bms_status_bits);

  String fields;
  fields.reserve(400);

  addFloat(fields, "temperature_inside",  data.temperature_inside);
  addFloat(fields, "humidity_inside",     data.humidity_inside);
  addFloat(fields, "dewpoint_inside",     data.dewpoint_inside);
  addFloat(fields, "abs_humidity_inside", data.abs_humidity_inside);
  addFloat(fields, "temperature_outside", data.temperature_outside);
  addFloat(fields, "humidity_outside",    data.humidity_outside);
  addFloat(fields, "dewpoint_outside",     data.dewpoint_outside);
  addFloat(fields, "abs_humidity_outside", data.abs_humidity_outside);
  addFloat(fields, "battery_voltage",     data.battery_voltage);
  addFloat(fields, "battery_soc",         data.battery_soc);

  addInt(fields, "bms_warning_bits", data.bms_warning_bits);
  addInt(fields, "bms_status_bits",  data.bms_status_bits);
  addInt(fields, "alarm_any",        w.any);
  addInt(fields, "alarm_critical",   w.critical);
  addInt(fields, "alarm_cell_ov",    w.cellOvp);
  addInt(fields, "alarm_cell_uv",    w.cellUvp);
  addInt(fields, "alarm_chg_oc",     w.chargeOc);
  addInt(fields, "alarm_dis_oc",     w.dischargeOc);
  addInt(fields, "alarm_mos_temp",   w.mosTemp);
  addInt(fields, "alarm_batt_temp",  w.batteryTemp);
  addInt(fields, "alarm_low_temp",   w.lowTemp);
  addInt(fields, "alarm_cell_delta", w.cellDelta);
  addInt(fields, "alarm_low_cap",    w.lowCapacity);
  addInt(fields, "chg_mos_on",       s.chargeMosOn);
  addInt(fields, "dis_mos_on",       s.dischargeMosOn);
  addInt(fields, "balancing",        s.balancing);

  String line;
  line.reserve(fields.length() + 64);
  line += "boat,device=";
  line += config.deviceName;
  line += ' ';                    // spatie tussen tags en velden
  line += fields;
  line += ' ';                    // spatie tussen velden en timestamp

  line += String(data.timestamp);
  return line;
}