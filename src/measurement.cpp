#include "measurement.h"

#include "sensors.h"
#include "bms.h"
#include "clock.h"
#include "output.h"

namespace {

struct Accumulator {
    Avg temperatureInside;
    Avg humidityInside;
    Avg dewpointInside;
    Avg absHumidityInside;
    Avg temperatureOutside;
    Avg humidityOutside;
    Avg dewpointOutside;
    Avg absHumidityOutside;
    Avg batteryVoltage;
    Avg batterySoc;

    // Bitvelden worden ge-OR'd in plaats van gemiddeld. Een alarm of een
    // balanceercyclus die maar een paar seconden duurt zou anders onzichtbaar
    // zijn, tenzij hij toevallig actief is op het moment van opslaan.
    uint16_t statusBits  = 0;
    uint16_t warningBits = 0;

    uint16_t sampleCount = 0;

    void reset()
    {
        temperatureInside.reset();
        humidityInside.reset();
        dewpointInside.reset();
        absHumidityInside.reset();
        temperatureOutside.reset();
        humidityOutside.reset();
        dewpointOutside.reset();
        absHumidityOutside.reset();
        batteryVoltage.reset();
        batterySoc.reset();

        statusBits  = 0;
        warningBits = 0;
        sampleCount = 0;
    }
};

Accumulator acc;

// Alleen loggen bij een toestandsverandering. Zonder deze check schrijft een
// losgetrokken BMS elke DASHBOARD_INTERVAL_MS een regel naar flash.
bool sensorsFailing = false;

void logStateChange(bool failing, bool& previous, const char* what)
{
    if (failing == previous) return;
    previous = failing;

    if (failing) outputWarning("MEASURE", String(what) + " read failed");
    else         outputInfo("MEASURE", String(what) + " read recovered");
}

}  // namespace

DataPoint takeMeasurement()
{
    DataPoint data = DataPoint();

    // readSensors() vult alle vier de sensorvelden zelf (NAN waar nodig),
    // readBMSData() laat deze twee ongemoeid als het uitlezen mislukt.
    data.battery_voltage = NAN;
    data.battery_soc     = NAN;

    logStateChange(!readSensors(data), sensorsFailing, "Sensor");

    // bms.cpp meldt zijn eigen toestandsovergangen, mét de oorzaak erbij.
    // Hier nog een regel bijschrijven zou alleen dubbelen.
    readBMSData(data);

    readTime(data);

    return data;
}

void accumulateSample(const DataPoint& sample)
{
    acc.temperatureInside.add(sample.temperature_inside);
    acc.humidityInside.add(sample.humidity_inside);
    acc.dewpointInside.add(sample.dewpoint_inside);
    acc.absHumidityInside.add(sample.abs_humidity_inside);
    acc.temperatureOutside.add(sample.temperature_outside);
    acc.humidityOutside.add(sample.humidity_outside);
    acc.dewpointOutside.add(sample.dewpoint_outside);
    acc.absHumidityOutside.add(sample.abs_humidity_outside);
    acc.batteryVoltage.add(sample.battery_voltage);
    acc.batterySoc.add(sample.battery_soc);

    acc.statusBits  |= sample.bms_status_bits;
    acc.warningBits |= sample.bms_warning_bits;

    acc.sampleCount++;
}

bool hasSamples()
{
    return acc.sampleCount > 0;
}

DataPoint finishAccumulation()
{
    DataPoint data = DataPoint();

    data.temperature_inside   = acc.temperatureInside.mean();
    data.humidity_inside      = acc.humidityInside.mean();
    data.dewpoint_inside      = acc.dewpointInside.mean();
    data.abs_humidity_inside  = acc.absHumidityInside.mean();
    data.temperature_outside  = acc.temperatureOutside.mean();
    data.humidity_outside     = acc.humidityOutside.mean();
    data.dewpoint_outside     = acc.dewpointOutside.mean();
    data.abs_humidity_outside = acc.absHumidityOutside.mean();
    data.battery_voltage     = acc.batteryVoltage.mean();
    data.battery_soc         = acc.batterySoc.mean();

    data.bms_status_bits  = acc.statusBits;
    data.bms_warning_bits = acc.warningBits;

    acc.reset();

    return data;
}
