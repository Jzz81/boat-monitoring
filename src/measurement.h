#pragma once

#include <Arduino.h>
#include "storage.h"

/*
Meten en middelen.

ONLINE mode: elke DASHBOARD_INTERVAL_MS wordt er gemeten. Die metingen voeden
het dashboard en worden meegeteld in een accumulator. Zodra het opslaginterval
voorbij is levert finishAccumulation() het gemiddelde over dat venster op als
één DataPoint.

OFFLINE mode: de accumulator wordt niet gebruikt. Daar is er precies één
meting per wake-up, die direct wordt opgeslagen.
*/

// Loopt gemiddelde bij. NaN-waarden (mislukte uitlezing) tellen niet mee,
// zodat één foute meting het gemiddelde niet vergiftigt. Is élke waarde in
// het venster NaN, dan is het gemiddelde ook NaN en laat addFloat() in
// influxdb.cpp het veld weg -- beter dan een verzonnen 0 in de database.
struct Avg {
    float    sum = 0.0f;
    uint16_t n   = 0;

    void  add(float v) { if (!isnan(v)) { sum += v; n++; } }
    float mean() const { return n > 0 ? sum / n : NAN; }
    void  reset()      { sum = 0.0f; n = 0; }
};

// Leest sensoren, BMS en tijd. Waarden die niet beschikbaar zijn blijven NAN.
DataPoint takeMeasurement();

// Telt een meting mee in het lopende venster.
void accumulateSample(const DataPoint& sample);

// True zodra er in dit venster minstens één meting is meegeteld.
bool hasSamples();

// Gemiddelde van het venster als één DataPoint; reset de accumulator.
// id, timestamp en time_valid worden hier NIET ingevuld -- dat doet de
// aanroeper vlak voor het opslaan.
DataPoint finishAccumulation();
