#pragma once

#include <Arduino.h>

/*
Handmatige verbindingstests, zodat je niet hoeft te wachten tot de volgende
upload om te weten of een netwerk of de InfluxDB-route werkt.

De wifi-test verbreekt noodzakelijkerwijs de verbinding waarover hij bediend
wordt: er is maar één radio. De test loopt daarom over meerdere loop-rondes,
bewaart het resultaat, en herstelt daarna zelf de oorspronkelijke verbinding.
De webpagina pollt het resultaat en komt vanzelf weer bij.
*/

enum class TestState {
    IDLE,
    RUNNING,
    PASSED,
    FAILED
};

// Start een test. Doen er al een: dan gebeurt er niets.
void startWifiTest(bool online);
void startInfluxTest();

/*
Leegt de volledige uploadwachtrij. uploadDataPoints() verstuurt per aanroep
maximaal één batch, dus dit loopt over meerdere loop-rondes door tot er niets
meer over is. Zo blijft de webserver tussen de batches door reageren.

Bedoeld om voor een firmware-update alles nog naar InfluxDB te krijgen: bij
een wijziging van het opslagformaat wordt measurements.bin weggegooid.
*/
void startForcedUpload();

// Elke loop aanroepen; werkt een lopende test af.
void pollDiagnostics();

// True zolang een test de radio in beslag neemt. handleNetwork() moet dan
// niet zelf gaan verbinden.
bool diagnosticsBusy();

String diagnosticsJson();
