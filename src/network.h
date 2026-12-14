#pragma once

#include <Arduino.h>

// Afloop van een niet-blokkerende verbindingspoging.
enum class WifiAttempt {
    IDLE,        // geen poging bezig en niet verbonden
    CONNECTING,  // poging loopt nog
    CONNECTED,   // verbonden
    FAILED       // poging verlopen zonder verbinding
};

bool initWifi();
String scanWifiJson();

// Blokkerende verbinding. Alleen gebruiken waar er toch niets anders te doen
// is: bij het opstarten en in OFFLINE mode vlak voor de deep sleep.
bool connectWifi(const String& ssid, const String& password);

/*
Niet-blokkerende variant, bedoeld voor loop(). startConnectAttempt() zet de
poging in gang en keert meteen terug; pollConnectAttempt() moet daarna elke
ronde aangeroepen worden en bepaalt de afloop.

Met keepAP blijft een draaiend fallback-AP in de lucht: de radio wordt dan
nooit uitgezet, ook niet als de poging mislukt.
*/
void startConnectAttempt(const String& ssid, const String& password, bool keepAP);
WifiAttempt pollConnectAttempt();
bool connectAttemptRunning();

bool disconnectWifi();
bool checkWifiConnected();
String wifiIpString();

bool startFallbackAP();
void stopFallbackAP();
bool fallbackApActive();
uint8_t fallbackApClients();
