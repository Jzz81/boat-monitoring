#pragma once

#include <Arduino.h>
#include "storage.h"
#include "config.h"

/*
Verstuurt maximaal MAX_UPLOAD_BATCH records in één HTTP-request.

Geeft het aantal verstuurde records terug, 0 als er niets te uploaden was,
of -1 bij een fout.

Met fromStart wordt het hele bestand van voor naar achter doorzocht in plaats
van alleen de aaneengesloten staart met niet-geuploade records. Dat is trager,
maar pikt ook records op die door een eerder afgebroken upload achteraan de
rij zijn blijven liggen. Gebruikt door de handmatige upload-knop.
*/
int uploadDataPoints(bool fromStart = false);
bool uploadInfluxData(const String dataString);

/*
Schrijft één testregel naar de geconfigureerde bucket en rapporteert de
uitkomst. Gebruikt bewust dezelfde route als een echte upload -- inclusief
token, org, bucket en de Cloudflare-headers -- want dat is precies wat je
wilt weten. De meting heet 'boat_selftest', zodat hij in InfluxDB eenvoudig
te scheiden is van de echte data.
*/
bool testInfluxConnection(String& message);
String createInfluxLine(const DataPoint& data);
String createInfluxMultiLine(const DataPoint dataPoints[24], 
                            const int count);
