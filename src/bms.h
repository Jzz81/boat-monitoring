#pragma once

#include <Arduino.h>
#include "storage.h"

// ---- Resultaat: kopieer/vervang de velden door die van je eigen struct -----
struct JkBmsData {
  // Meetwaarden
  float    totalVoltage_V;
  float    current_A;            // + = laden, - = ontladen
  uint8_t  soc_pct;
  float    mosTemp_C, temp1_C, temp2_C;
  uint8_t  cellCount;            // hoogste celnummer in 0x79
  uint16_t cellVoltage_mV[24];
  uint16_t cellMin_mV, cellMax_mV, cellDelta_mV;   // alleen cellen > 0 mV
  uint16_t cycles;
  uint32_t cycleCapacity_Ah;
  uint16_t warningBits, statusBits;
  uint32_t uptime_min;
  // Instellingen (selectie)
  uint8_t  cellCountSetting;
  uint32_t capacity_Ah;
  float    packOvp_V, packUvp_V;
  uint16_t cellOvp_mV, cellOvpRecover_mV, cellUvp_mV, cellUvpRecover_mV;
  uint16_t cellDeltaProt_mV;
  uint16_t dischargeOcp_A, chargeOcp_A;
  uint16_t balanceStart_mV, balanceDelta_mV;
  bool     balanceSwitch, chargeMosSwitch, dischargeMosSwitch;
  uint8_t  batteryType;
  char     deviceId[12], swVersion[20], manufacturerId[28];
};


// ---- Bitposities (0x8B = alarmen, 0x8C = status) ---------------------------
enum JkWarnBit : uint8_t {
  JK_W_LOW_CAPACITY   = 0,
  JK_W_MOS_TEMP       = 1,
  JK_W_CHG_OVP_PACK   = 2,   // totaalspanning laden
  JK_W_DIS_UVP_PACK   = 3,   // totaalspanning ontladen
  JK_W_BATT_TEMP      = 4,
  JK_W_CHG_OC         = 5,
  JK_W_DIS_OC         = 6,
  JK_W_CELL_DELTA     = 7,
  JK_W_CASE_TEMP      = 8,
  JK_W_LOW_TEMP       = 9,
  JK_W_CELL_OVP       = 10,
  JK_W_CELL_UVP       = 11
};

enum JkStatusBit : uint8_t {
  JK_S_CHG_MOS_ON     = 0,
  JK_S_DIS_MOS_ON     = 1,
  JK_S_BALANCING      = 2,
  JK_S_BATTERY_DOWN   = 3
};

// ---- Gedecodeerde structs --------------------------------------------------
struct JkWarnings {
  bool lowCapacity;
  bool mosTemp;
  bool chargeOvpPack;
  bool dischargeUvpPack;
  bool batteryTemp;
  bool chargeOc;
  bool dischargeOc;
  bool cellDelta;
  bool caseTemp;
  bool lowTemp;
  bool cellOvp;
  bool cellUvp;
  uint8_t unknownBits;      // bits 12..15 (ruwe waarde, shift 12)
  bool any;                 // minstens één bekend alarm actief
  bool critical;            // cel-OV, cel-UV, laad-OC of ontlaad-OC
};

struct JkStatus {
  bool chargeMosOn;
  bool dischargeMosOn;
  bool balancing;
  bool batteryDown;
  uint8_t unknownBits;      // bits 4..15 (ruwe waarde, shift 4 -> alleen onderste 8 bits)
};


void BMS_comms_init();
void debugBMSRead();
bool readBmsFrame();
bool validateChecksum(const uint8_t *buf, size_t len);
static void copyStr(char *dst, size_t dstSize, const uint8_t *src, size_t n);
static size_t jkFieldSize(uint8_t id);
bool parseBmsFrame(const uint8_t *f, size_t len, JkBmsData &d);
bool readBMSData(DataPoint& data);
JkWarnings decodeWarnings(uint16_t w);
JkStatus decodeStatus(uint16_t s);
