#pragma once

#include "storage.h"

enum class webserverMode {
    MODE_UNKNOWN,
    MODE_NORMAL,
    MODE_FALLBACK,
    MODE_ERROR
};
extern webserverMode serverMode;

void initWebServer();
void stopWebserver();
void handleRoot();
void handleLogData();
void handleWebServer();
void handleWifiScan();
void handleWifiStatus();
void handleConnectionsPage();
void handleTestStatus();
void setCurrentData(const DataPoint& data);
void handleData();
void handleSettings();
void handleSaveSettings();
void handleClearMeasurements();
void handleLogPage();
void handleWifiSetupPage();
