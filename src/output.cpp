#include "output.h"

#include <LittleFS.h>
#include "clock.h"

namespace
{
const char* LOG_FILE      = "/log.txt";
const char* LOG_TMP_FILE  = "/log.tmp";
const char* PROBLEMS_FILE = "/problems.txt";
const char* PROBLEMS_TMP  = "/problems.tmp";

// bevat de RAM-vrije trim-logica 
void trimFile(const char* path, const char* tempPath,
              size_t maxSize, size_t keepLines)
{
  File source = LittleFS.open(path, "r");
  if (!source) {
    return;
  }

  size_t fileSize = source.size();
  if (fileSize <= maxSize) {
    source.close();
    return;
  }

  uint8_t buf[256];

  // Pass 1: regels tellen
  size_t totalLines = 0;
  uint8_t lastByte = '\n';
  while (source.available()) {
    size_t n = source.read(buf, sizeof(buf));
    if (n == 0) break;
    for (size_t i = 0; i < n; i++) if (buf[i] == '\n') totalLines++;
    lastByte = buf[n - 1];
  }
  if (lastByte != '\n') totalLines++;          // laatste regel zonder newline

  size_t skipLines = (totalLines > keepLines) ? totalLines - keepLines : 0;

  // Pass 2: de eerste 'skipLines' regels overslaan, de rest kopiëren
  source.seek(0);
  LittleFS.remove(tempPath);
  File temp = LittleFS.open(tempPath, "w");
  if (!temp) {
    source.close();
    outputWarning("LOG", "Kan tijdelijk bestand niet openen");
    return;
  }

  size_t skipped = 0;
  size_t written = 0;
  while (source.available()) {
    size_t n = source.read(buf, sizeof(buf));
    if (n == 0) break;

    size_t start = 0;
    while (skipped < skipLines && start < n) {
      if (buf[start++] == '\n') skipped++;
    }
    if (start < n) {
      written += temp.write(buf + start, n - start);
    }
  }
  source.close();
  temp.close();

  // Controle vóór vervangen
  if (written == 0) {
    LittleFS.remove(tempPath);
    outputWarning("LOG", "Trim levert leeg bestand op, origineel behouden");
    return;
  }

  if (LittleFS.remove(path) && LittleFS.rename(tempPath, path)) {
    outputInfo("LOG", "Opgeschoond: " + String((unsigned)written) + " bytes, " +
                      String((unsigned)(totalLines - skipLines)) + " regels");
  } else {
    outputWarning("LOG", "Fout bij vervangen logbestand");
  }
}


// Schrijft één regel in append-modus naar het opgegeven bestand
bool appendLine(const char* path, const String& line)
{
    if (!LittleFS.exists(path))
    {
        File created = LittleFS.open(path, FILE_WRITE);   // maakt het bestand aan
        if (created) created.close();
    }

    File file = LittleFS.open(path, FILE_APPEND);
    if (!file)
    {
        Serial.print("ERROR | OUTPUT | Could not open ");
        Serial.println(path);
        return false;
    }

    file.println(line);
    file.close();
    return true;
}

void writeOutput(const char* level,
                 const char* source,
                 const String& message,
                 bool isProblem)
{
    uint32_t timestamp = getTimestamp();

    // Eén keer de regel opbouwen, voor beide bestanden
    String line;
    line.reserve(message.length() + 40);
    line += timestamp;
    line += '|';
    line += level;
    line += '|';
    line += source;
    line += '|';
    line += message;

    // Naar Serial
    Serial.print(timestamp);
    Serial.print(" | ");
    Serial.print(level);
    Serial.print(" | ");
    Serial.print(source);
    Serial.print(" | ");
    Serial.println(message);

    // Naar logbestand(en)
    appendLine(LOG_FILE, line);

    if (isProblem)
    {
        appendLine(PROBLEMS_FILE, line);
    }
}
}

void outputTrimLogs()
{
    trimFile(LOG_FILE,      LOG_TMP_FILE,  100 * 1024, 500);
    trimFile(PROBLEMS_FILE, PROBLEMS_TMP,   50 * 1024, 500);
}

void outputInfo(const char* source, const String& message)
{
    writeOutput("INFO", source, message, false);
}

void outputWarning(const char* source, const String& message)
{
    writeOutput("WARNING", source, message, true);
}

void outputError(const char* source, const String& message)
{
    writeOutput("ERROR", source, message, true);
}

void outputSerial(const String& value)
{
    Serial.print(value);
}

void outputSerial(const char* value)
{
    Serial.print(value);
}

void outputSerial(int value)
{
    Serial.print(value);
}

void outputSerial(unsigned int value)
{
    Serial.print(value);
}

void outputSerial(long value)
{
    Serial.print(value);
}

void outputSerial(unsigned long value)
{
    Serial.print(value);
}

void outputSerial(float value)
{
    Serial.print(value);
}

void outputSerial(double value)
{
    Serial.print(value);
}

void outputSerial(bool value)
{
    Serial.print(value ? "true" : "false");
}