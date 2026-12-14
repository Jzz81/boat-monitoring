/*
sensor communications
SHT31 sensors
SHT31: SCL-> wit, SAA(SDA)->geel
UTP Cat 6 cable for Outside sensor:
pair 1:
darkblue -> SDA
lightblue -> GND
pair 2:
darkgreen -> SCL
lightgreen -> GND
pair 3:
orange -> 3,3V
white -> GND
pair 4:
spare
*/

#include "sensors.h"
#include <Wire.h>
#include "output.h"

Adafruit_SHT31 sht31_inside = Adafruit_SHT31();
Adafruit_SHT31 sht31_outside = Adafruit_SHT31();

static bool insideFound = false;
static bool outsideFound = false;

namespace {
constexpr float MAGNUS_A = 17.62f;
constexpr float MAGNUS_B = 243.12f;   // graden C
}

float dewPointC(float temperatureC, float relativeHumidityPct)
{
    if (isnan(temperatureC) || isnan(relativeHumidityPct)) return NAN;
    if (relativeHumidityPct <= 0.0f || relativeHumidityPct > 100.0f) return NAN;

    const float gamma = logf(relativeHumidityPct / 100.0f) +
                        (MAGNUS_A * temperatureC) / (MAGNUS_B + temperatureC);

    return (MAGNUS_B * gamma) / (MAGNUS_A - gamma);
}

float absoluteHumidityGm3(float temperatureC, float relativeHumidityPct)
{
    if (isnan(temperatureC) || isnan(relativeHumidityPct)) return NAN;
    if (relativeHumidityPct < 0.0f || relativeHumidityPct > 100.0f) return NAN;

    // Verzadigingsdampdruk in hPa, daarna de werkelijke dampdruk.
    const float es = 6.112f * expf((MAGNUS_A * temperatureC) /
                                   (MAGNUS_B + temperatureC));
    const float e  = es * (relativeHumidityPct / 100.0f);

    // AH = 216.68 * e / T(K), met e in hPa.
    return 216.68f * e / (temperatureC + 273.15f);
}

bool loadSensorCommunication()
{
    Wire.begin();

    insideFound  = sht31_inside.begin(0x44);
    outsideFound = sht31_outside.begin(0x45);

    if (!insideFound)  outputWarning("SENSORS", "SHT31_inside not found!");
    if (!outsideFound) outputWarning("SENSORS", "SHT31_outside not found!");

    if (insideFound && outsideFound)
    {
        outputInfo("SENSORS", "Both sensors found!");
        return true;
    }
    return false;
}

bool readSensors(DataPoint& data)
{
    bool ok = true;

    if (insideFound)
    {
        data.temperature_inside = sht31_inside.readTemperature();
        data.humidity_inside    = sht31_inside.readHumidity();
        if (isnan(data.temperature_inside) || isnan(data.humidity_inside))
            ok = false;
    }
    else
    {
        data.temperature_inside = NAN;
        data.humidity_inside    = NAN;
        ok = false;
    }

    if (outsideFound)
    {
        data.temperature_outside = sht31_outside.readTemperature();
        data.humidity_outside    = sht31_outside.readHumidity();
        if (isnan(data.temperature_outside) || isnan(data.humidity_outside))
            ok = false;
    }
    else
    {
        data.temperature_outside = NAN;
        data.humidity_outside    = NAN;
        ok = false;
    }

    // Afgeleiden meerekenen. NAN in de bron geeft vanzelf NAN hier.
    data.dewpoint_inside      = dewPointC(data.temperature_inside,
                                          data.humidity_inside);
    data.abs_humidity_inside  = absoluteHumidityGm3(data.temperature_inside,
                                                    data.humidity_inside);
    data.dewpoint_outside     = dewPointC(data.temperature_outside,
                                          data.humidity_outside);
    data.abs_humidity_outside = absoluteHumidityGm3(data.temperature_outside,
                                                    data.humidity_outside);

    return ok;
}