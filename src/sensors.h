#pragma once

#include <Arduino.h>
#include <Adafruit_SHT31.h>
#include "storage.h"

/*
Afgeleide vochtgrootheden. Beide zijn pure functies van temperatuur en
relatieve vochtigheid; ze gebruiken de Magnus-formule met de
Sonntag-coefficienten (geldig van circa -45 tot 60 graden C).

Geven NAN terug bij ongeldige invoer, zodat een mislukte sensoruitlezing
vanzelf doorwerkt naar een leeg veld in plaats van een verzonnen getal.
*/
float dewPointC(float temperatureC, float relativeHumidityPct);
float absoluteHumidityGm3(float temperatureC, float relativeHumidityPct);

bool loadSensorCommunication();
bool readSensors(DataPoint& data);