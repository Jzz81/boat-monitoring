#include "bms.h"
#include "output.h"
#include "storage.h"

/*
bms communication file
UART communication with JK B2A8S20P-HC BMS

                UART-TTL
┌──────────┐                ┌─────────┐
│          │<----- RX ----->│         │
│  JK-BMS  │<----- TX ----->│ ESP32/  │
│          │<----- GND ---->│ ESP8266 │<-- 3.3V
│          │                │         │<-- GND
└──────────┘                └─────────┘

# UART-TTL (GPS) socket (4 Pin, JST 1.25mm pitch)
┌─── ─────── ────┐
│                │
│ O   O   O   O  │
│GND  RX  TX VBAT│
└────────────────┘
  │   │   │
  │   │   └─── D7 (`rx_pin`) (yellow)
  │   └─────── D6 (`tx_pin`) (green)
  └─────────── GND (black)
  */
/*
 * JK BMS (B2A8S20P-HC) UART-frame, commando 0x06 ("lees alle data")
 * Alle meerbyte-waarden zijn big-endian (MSB eerst).
 * Voorbeeldwaarden komen uit een echt frame (267 bytes).
 *
 * ── HEADER (11 bytes) ──────────────────────────────────────────────
 *  idx  len  veld          voorbeeld    toelichting
 *    0   2   start         4E 57        vast
 *    2   2   lengte        01 09        = 265. Telt vanaf dit veld t/m checksum,
 *                                       dus totale framelengte = lengte + 2
 *    4   4   terminal-ID   00 00 00 00
 *    8   1   commando      06           06 = lees alles
 *    9   1   bron          00           00 = BMS
 *   10   1   type          01           01 = antwoord
 *
 * ── DATA (vanaf idx 11): herhaling van [ID 1 byte][waarde N bytes] ──
 *  ID    len  betekenis                      voorbeeld      schaal / eenheid
 *  0x79  1+3n celspanningen (1e byte = n)    18 | 01 0C D7  per cel: [nr][mV hi][mV lo]
 *  0x80  2   MOSFET-temp                     00 17          zie temp-regel* → 23 °C
 *  0x81  2   temp sensor 1                   00 8C          → -40 °C (= niet aangesloten)
 *  0x82  2   temp sensor 2                   00 8C          idem
 *  0x83  2   totaalspanning                  05 22          x0,01 V  → 13,14 V
 *  0x84  2   stroom                          00 00          x0,01 A, bit15 = 1 laden, 0 ontladen
 *  0x85  1   SOC                             00             %
 *  0x86  1   aantal temp-sensoren            02
 *  0x87  2   aantal cycli                    00 00
 *  0x89  4   totale cyclus-capaciteit        00 00 00 00    Ah
 *  0x8A  2   aantal cellen (strings)         00 08
 *  0x8B  2   waarschuwingen (bitmask)        00 00          bit0 lage cap., bit1 MOS-temp, bit2 laad-OV,
 *                                                           bit3 ontlaad-UV, bit4 accu-temp, bit5 laad-OC,
 *                                                           bit6 ontlaad-OC, bit7 cel-delta, bit8 behuizing-temp,
 *                                                           bit9 lage temp, bit10 cel-OV, bit11 cel-UV
 *  0x8C  2   status (bitmask)                00 08          bit0 laad-MOS aan, bit1 ontlaad-MOS aan,
 *                                                           bit2 balanceren, bit3 accu "down"
 *  0x8E  2   OVP totaalspanning              0B 40          x0,01 V → 28,80 V
 *  0x8F  2   UVP totaalspanning              08 20          x0,01 V → 20,80 V
 *  0x90  2   OVP cel                         0E 10          mV → 3600
 *  0x91  2   OVP cel herstel                 0D DE          mV → 3550
 *  0x92  2   OVP cel vertraging              00 03          s
 *  0x93  2   UVP cel                         0A 28          mV → 2600
 *  0x94  2   UVP cel herstel                 0A 5A          mV → 2650
 *  0x95  2   UVP cel vertraging              00 03          s
 *  0x96  2   max. celverschil                01 2C          mV → 300
 *  0x97  2   ontlaad-overstroom              00 C8          A  → 200
 *  0x98  2   ontlaad-overstroom vertraging   01 2C          s  → 300
 *  0x99  2   laad-overstroom                 00 19          A  → 25
 *  0x9A  2   laad-overstroom vertraging      00 1E          s  → 30
 *  0x9B  2   balanceren start-spanning       0D 48          mV → 3400
 *  0x9C  2   balanceren start-verschil       00 0A          mV → 10
 *  0x9D  1   balanceerschakelaar             01             0 uit, 1 aan
 *  0x9E  2   MOS-temp bescherming            00 64          °C → 100
 *  0x9F  2   MOS-temp herstel                00 50          °C → 80
 *  0xA0  2   accu-temp bescherming           00 46          °C → 70
 *  0xA1  2   accu-temp herstel               00 3C          °C → 60
 *  0xA2  2   temp-verschil bescherming       00 14          °C → 20
 *  0xA3  2   laden hoge temp                 00 46          °C
 *  0xA4  2   ontladen hoge temp              00 46          °C
 *  0xA5  2   laden lage temp                 FF EC          signed int16 → -20 °C
 *  0xA6  2   laden lage temp herstel         FF F6          signed int16 → -10 °C
 *  0xA7  2   ontladen lage temp              FF EC          signed int16 → -20 °C
 *  0xA8  2   ontladen lage temp herstel      FF F6          signed int16 → -10 °C
 *  0xA9  1   aantal cellen (instelling)      08
 *  0xAA  4   accucapaciteit (instelling)     00 00 01 3A    Ah → 314
 *  0xAB  1   laad-MOS schakelaar             00             0 uit, 1 aan
 *  0xAC  1   ontlaad-MOS schakelaar          00             0 uit, 1 aan
 *  0xAD  2   stroomkalibratie                03 EF
 *  0xAE  1   apparaatadres                   01
 *  0xAF  1   accutype                        00             0 LFP, 1 NCM, 2 LTO
 *  0xB0  2   sleep-wachttijd                 00 0A          s
 *  0xB1  1   lage-capaciteit alarm           14             % → 20
 *  0xB2  10  wachtwoord (ASCII)              "123456"
 *  0xB3  1   speciale lader-schakelaar       00
 *  0xB4  8   apparaat-ID (ASCII)             "Input Us"
 *  0xB5  4   productiedatum (ASCII)          "2610"
 *  0xB6  4   looptijd systeem                00 00 01 67    minuten → 359
 *  0xB7  15  softwareversie (ASCII)          "11A_____S11.54_"
 *  0xB8  1   start stroomkalibratie          00
 *  0xB9  4   werkelijke capaciteit           00 00 01 3A    Ah → 314
 *  0xBA  24  fabrikant-ID (ASCII)            "Input Userda407272C2833"
 *  0xC0  1   protocolversie                  01
 *
 *  * temp-regel: raw 0..100 = 0..100 °C, raw > 100 = -(raw-100) °C
 *
 * ── TRAILER (9 bytes) ───────────────────────────────────────────────
 *  total-9  4  record-nr     00 00 00 00
 *  total-5  1  eind-ID       68
 *  total-4  4  checksum      00 00 49 FC  = som van bytes 0 t/m total-5 (laagste 16 bit)
 */

// Definieer de pinnen voor UART1 op de ESP32-C3
// Pas deze aan op basis van jouw fysieke bedrading!

constexpr uint32_t BMS_BAUD = 115200;
constexpr size_t   BMS_MAX_FRAME = 512;      // ruim genoeg voor 8-24 cellen
constexpr uint32_t BMS_TIMEOUT_MS = 1000;

#define JK_RX_PIN 20  // ESP32-C3 RX -> BMS TX
#define JK_TX_PIN 21  // ESP32-C3 TX -> BMS RX

uint8_t frame[BMS_MAX_FRAME];
size_t  frameLen = 0;          // werkelijke lengte van het laatst ontvangen frame

// HardwareSerial op UART1
HardwareSerial JkBmsSerial(1);

const uint8_t jkReadCommand[] = {
  0x4E, 0x57, 0x00, 0x13, 0x00, 0x00, 0x00, 0x00, 
  0x06, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
  0x68, 0x00, 0x00, 0x01, 0x29
};

void BMS_comms_init() {
  JkBmsSerial.setRxBufferSize(1024);   // MOET voor begin() staan
  JkBmsSerial.begin(BMS_BAUD, SERIAL_8N1, JK_RX_PIN, JK_TX_PIN);
  JkBmsSerial.setTimeout(200);         // timeout per readBytes()
  outputInfo("BMS", "BMSInterface gestart");
}

namespace {

/*
De BMS wordt in ONLINE mode elke DASHBOARD_INTERVAL_MS uitgelezen. Een
losgetrokken of zwijgende BMS zou dan elke twee seconden een regel naar flash
schrijven. Daarom wordt er alleen gelogd als de toestand verandert -- en bij
de eerste uitlezing na het opstarten, want die begint op UNKNOWN.

Verandert alleen de oorzaak (bijvoorbeeld van checksumfout naar helemaal geen
antwoord), dan is dat ook een verandering en wordt het wel gemeld.
*/
enum class BmsState : uint8_t { UNKNOWN, OK, NO_FRAME, BAD_PARSE };

BmsState bmsState = BmsState::UNKNOWN;
char     bmsReported[72] = "";

// Reden van de laatste mislukking. De frameroutines vullen dit in plaats van
// zelf te printen; readBMSData() beslist of het gelogd wordt.
char bmsError[72] = "";

void reportBmsState(BmsState state, const char* detail)
{
    if (state == bmsState && strcmp(detail, bmsReported) == 0) return;

    bmsState = state;
    strncpy(bmsReported, detail, sizeof(bmsReported) - 1);
    bmsReported[sizeof(bmsReported) - 1] = '\0';

    if (state == BmsState::OK) outputInfo("BMS", detail);
    else                       outputWarning("BMS", detail);
}

}  // namespace

// Leest 1 compleet frame. Geeft true terug als lengte + checksum kloppen.
// Bij succes bevat 'frame' het hele frame en 'frameLen' de totale lengte.
bool readBmsFrame() {
  frameLen = 0;

  // Oude data weggooien en commando sturen
  while (JkBmsSerial.available()) JkBmsSerial.read();
  JkBmsSerial.write(jkReadCommand, sizeof(jkReadCommand));

  // 1. Synchroniseren op startbytes 0x4E 0x57
  unsigned long start = millis();
  bool gotHeader = false;
  int prev = -1;
  while (millis() - start < BMS_TIMEOUT_MS) {
    if (!JkBmsSerial.available()) { delay(1); continue; }
    int b = JkBmsSerial.read();
    if (prev == 0x4E && b == 0x57) { gotHeader = true; break; }
    prev = b;
  }
  if (!gotHeader) {
    snprintf(bmsError, sizeof(bmsError), "Geen startbytes ontvangen van de JK BMS");
    return false;
  }
  frame[0] = 0x4E;
  frame[1] = 0x57;

  // 2. Lengteveld (2 bytes, big-endian)
  if (JkBmsSerial.readBytes(&frame[2], 2) != 2) {
    snprintf(bmsError, sizeof(bmsError), "Timeout bij lezen van het lengteveld");
    return false;
  }
  uint16_t lengthField = (frame[2] << 8) | frame[3];
  size_t total = (size_t)lengthField + 2;      // + de 2 startbytes

  if (total < 21 || total > BMS_MAX_FRAME) {
    snprintf(bmsError, sizeof(bmsError),
             "Ongeldige framelengte: veld=%u totaal=%u", lengthField, (unsigned)total);
    return false;
  }

  // 3. Rest van het frame lezen
  size_t remaining = total - 4;
  size_t got = JkBmsSerial.readBytes(&frame[4], remaining);
  if (got != remaining) {
    snprintf(bmsError, sizeof(bmsError),
             "Frame onvolledig: %u van %u bytes", (unsigned)(got + 4), (unsigned)total);
    return false;
  }

  // 4. Controle end-identifier en checksum
  if (frame[total - 5] != 0x68) {
    snprintf(bmsError, sizeof(bmsError),
             "End-identifier 0x%02X, verwacht 0x68", frame[total - 5]);
    return false;
  }
  if (!validateChecksum(frame, total)) {
    snprintf(bmsError, sizeof(bmsError), "Checksum van het BMS-frame klopt niet");
    return false;
  }

  frameLen = total;
  return true;
}


// Som van alle bytes behalve de laatste 4 (checksum) vergelijken met de ontvangen checksum
bool validateChecksum(const uint8_t *buf, size_t len) {
  if (len < 8) return false;

  uint32_t sum = 0;
  for (size_t i = 0; i < len - 4; i++) {
    sum += buf[i];
  }
  sum &= 0xFFFF;

  uint32_t received =
      ((uint32_t)buf[len - 4] << 24) | ((uint32_t)buf[len - 3] << 16) |
      ((uint32_t)buf[len - 2] << 8)  |  (uint32_t)buf[len - 1];

  return sum == received;
}
// ---- Hulpfuncties ---------------------------------------------------------
static inline uint16_t rd16(const uint8_t *p) { return ((uint16_t)p[0] << 8) | p[1]; }
static inline uint32_t rd32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline float jkTemp(uint16_t raw) { return raw <= 100 ? (float)raw : -(float)(raw - 100); }

static void copyStr(char *dst, size_t dstSize, const uint8_t *src, size_t n) {
  size_t i = 0;
  for (; i < n && i < dstSize - 1 && src[i]; i++) dst[i] = (char)src[i];
  dst[i] = 0;
}

// Aantal waardebytes per ID (0x79 heeft een eigen lengtebyte en zit hier niet in)
static size_t jkFieldSize(uint8_t id) {
  switch (id) {
    case 0x85: case 0x86: case 0x9D: case 0xA9: case 0xAB: case 0xAC:
    case 0xAE: case 0xAF: case 0xB1: case 0xB3: case 0xB8: case 0xC0:
      return 1;
    case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x87:
    case 0x8A: case 0x8B: case 0x8C: case 0xAD: case 0xB0:
      return 2;
    case 0x89: case 0xAA: case 0xB5: case 0xB6: case 0xB9:
      return 4;
    case 0xB2: return 10;
    case 0xB4: return 8;
    case 0xB7: return 15;
    case 0xBA: return 24;
    default:
      if (id >= 0x8E && id <= 0xA8) return 2;   // alle instellingen 0x8E..0xA8 (behalve 0x9D)
      return 0;                                  // onbekend
  }
}

// ---- Parser ----------------------------------------------------------------
// f/len = gevalideerd frame uit readBmsFrame(). Geeft true bij succes.
bool parseBmsFrame(const uint8_t *f, size_t len, JkBmsData &d) {
  if (len < 21 || f[0] != 0x4E || f[1] != 0x57) return false;

  const size_t dataEnd = len - 9;   // trailer = record-nr(4) + eind-ID(1) + checksum(4)
  size_t pos = 11;                  // eerste data-ID
  d.cellCount = 0;

  while (pos < dataEnd) {
    const uint8_t id = f[pos++];
    size_t n;

    if (id == 0x79) {               // celspanningen: eigen lengtebyte
      if (pos >= dataEnd) return false;
      n = f[pos++];
    } else {
      n = jkFieldSize(id);
      if (n == 0) {
        snprintf(bmsError, sizeof(bmsError),
                 "Onbekend data-ID 0x%02X op index %u", id, (unsigned)(pos - 1));
        return false;               // lengte onbekend, dus niet verder kunnen parsen
      }
    }
    if (pos + n > dataEnd) return false;
    const uint8_t *p = f + pos;

    switch (id) {
      case 0x79: {
        uint16_t mn = 0xFFFF, mx = 0;
        for (size_t i = 0; i + 2 < n; i += 3) {
          uint8_t nr = p[i];
          if (nr < 1 || nr > 24) continue;
          uint16_t mv = rd16(p + i + 1);
          d.cellVoltage_mV[nr - 1] = mv;
          if (nr > d.cellCount) d.cellCount = nr;
          if (mv > 0) { if (mv < mn) mn = mv; if (mv > mx) mx = mv; }
        }
        d.cellMin_mV   = (mx > 0) ? mn : 0;
        d.cellMax_mV   = mx;
        d.cellDelta_mV = mx - d.cellMin_mV;
        break;
      }
      case 0x80: d.mosTemp_C = jkTemp(rd16(p)); break;
      case 0x81: d.temp1_C   = jkTemp(rd16(p)); break;
      case 0x82: d.temp2_C   = jkTemp(rd16(p)); break;
      case 0x83: d.totalVoltage_V = rd16(p) * 0.01f; break;
      case 0x84: {
        uint16_t raw = rd16(p);
        float a = (raw & 0x7FFF) * 0.01f;
        d.current_A = (raw & 0x8000) ? a : -a;      // bit15 = laden
        break;
      }
      case 0x85: d.soc_pct = p[0]; break;
      case 0x87: d.cycles = rd16(p); break;
      case 0x89: d.cycleCapacity_Ah = rd32(p); break;
      case 0x8B: d.warningBits = rd16(p); break;
      case 0x8C: d.statusBits  = rd16(p); break;
      case 0x8E: d.packOvp_V = rd16(p) * 0.01f; break;
      case 0x8F: d.packUvp_V = rd16(p) * 0.01f; break;
      case 0x90: d.cellOvp_mV        = rd16(p); break;
      case 0x91: d.cellOvpRecover_mV = rd16(p); break;
      case 0x93: d.cellUvp_mV        = rd16(p); break;
      case 0x94: d.cellUvpRecover_mV = rd16(p); break;
      case 0x96: d.cellDeltaProt_mV  = rd16(p); break;
      case 0x97: d.dischargeOcp_A    = rd16(p); break;
      case 0x99: d.chargeOcp_A       = rd16(p); break;
      case 0x9B: d.balanceStart_mV   = rd16(p); break;
      case 0x9C: d.balanceDelta_mV   = rd16(p); break;
      case 0x9D: d.balanceSwitch     = p[0]; break;
      case 0xA9: d.cellCountSetting  = p[0]; break;
      case 0xAA: d.capacity_Ah       = rd32(p); break;
      case 0xAB: d.chargeMosSwitch    = p[0]; break;
      case 0xAC: d.dischargeMosSwitch = p[0]; break;
      case 0xAF: d.batteryType = p[0]; break;
      case 0xB4: copyStr(d.deviceId,       sizeof(d.deviceId),       p, n); break;
      case 0xB6: d.uptime_min = rd32(p); break;
      case 0xB7: copyStr(d.swVersion,      sizeof(d.swVersion),      p, n); break;
      case 0xBA: copyStr(d.manufacturerId, sizeof(d.manufacturerId), p, n); break;
      default: break;   // bekend ID, maar niet opgeslagen (zie tabel bovenaan)
    }
    pos += n;
  }
  return true;
}

// ---- Gebruik ---------------------------------------------------------------
void debugBMSRead() {
  bmsError[0] = '\0';

  if (!readBmsFrame())
  {
    Serial.printf("Frame lezen mislukt: %s\n",
                  bmsError[0] ? bmsError : "onbekende oorzaak");
    return;
  }

  JkBmsData d = {};
  if (!parseBmsFrame(frame, frameLen, d)) {
    Serial.printf("Parsen mislukt: %s\n",
                  bmsError[0] ? bmsError : "onbekende oorzaak");
    return;
  }

  Serial.printf("Pack: %.2f V  %.2f A  SOC %u%%\n", d.totalVoltage_V, d.current_A, d.soc_pct);
  Serial.printf("Temp: MOS %.0f  T1 %.0f  T2 %.0f C\n", d.mosTemp_C, d.temp1_C, d.temp2_C);
  for (uint8_t i = 0; i < d.cellCount; i++)
    Serial.printf("Cel %u: %u mV\n", i + 1, d.cellVoltage_mV[i]);
  Serial.printf("Min %u / Max %u / Delta %u mV\n", d.cellMin_mV, d.cellMax_mV, d.cellDelta_mV);
}

bool readBMSData(DataPoint& data) {
  bmsError[0] = '\0';

  if (!readBmsFrame())
  {
    reportBmsState(BmsState::NO_FRAME,
                   bmsError[0] ? bmsError : "Geen antwoord van de BMS");
    return false;
  }

  JkBmsData d = {};
  if (!parseBmsFrame(frame, frameLen, d)) {
    reportBmsState(BmsState::BAD_PARSE,
                   bmsError[0] ? bmsError : "BMS-frame niet te parsen");
    return false;
  }
  data.battery_soc = d.soc_pct;
  data.battery_voltage = d.totalVoltage_V;
  data.bms_status_bits = d.statusBits;
  data.bms_warning_bits = d.warningBits;

  reportBmsState(BmsState::OK, "BMS uitlezen OK");
  return true;
}

// ---- Decoders --------------------------------------------------------------
static inline bool bitOf(uint16_t v, uint8_t bit) { return (v >> bit) & 1u; }

JkWarnings decodeWarnings(uint16_t w)
{
  JkWarnings r;
  r.lowCapacity      = bitOf(w, JK_W_LOW_CAPACITY);
  r.mosTemp          = bitOf(w, JK_W_MOS_TEMP);
  r.chargeOvpPack    = bitOf(w, JK_W_CHG_OVP_PACK);
  r.dischargeUvpPack = bitOf(w, JK_W_DIS_UVP_PACK);
  r.batteryTemp      = bitOf(w, JK_W_BATT_TEMP);
  r.chargeOc         = bitOf(w, JK_W_CHG_OC);
  r.dischargeOc      = bitOf(w, JK_W_DIS_OC);
  r.cellDelta        = bitOf(w, JK_W_CELL_DELTA);
  r.caseTemp         = bitOf(w, JK_W_CASE_TEMP);
  r.lowTemp          = bitOf(w, JK_W_LOW_TEMP);
  r.cellOvp          = bitOf(w, JK_W_CELL_OVP);
  r.cellUvp          = bitOf(w, JK_W_CELL_UVP);
  r.unknownBits      = (uint8_t)(w >> 12);                 // 4 bits
  r.any              = (w & 0x0FFF) != 0;
  r.critical         = r.cellOvp || r.cellUvp || r.chargeOc || r.dischargeOc;
  return r;
}

JkStatus decodeStatus(uint16_t s)
{
  JkStatus r;
  r.chargeMosOn    = bitOf(s, JK_S_CHG_MOS_ON);
  r.dischargeMosOn = bitOf(s, JK_S_DIS_MOS_ON);
  r.balancing      = bitOf(s, JK_S_BALANCING);
  r.batteryDown    = bitOf(s, JK_S_BATTERY_DOWN);
  r.unknownBits    = (uint8_t)((s >> 4) & 0xFF);
  return r;
}