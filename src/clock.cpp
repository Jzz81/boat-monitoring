#include "clock.h"
#include <sys/time.h>
#include <time.h>   // nodig voor configTime()
#include "esp_sntp.h"
#include "output.h"
#include "storage.h"

// Echte tijd op het moment van de laatste geslaagde synchronisatie. Dit is
// het anker waartussen de driftcorrectie interpoleert. Overleeft deep sleep,
// maar niet een stroomonderbreking -- daarna is er geen anker en worden de
// metingen van vóór de eerste sync bij het uploaden afgewezen.
RTC_DATA_ATTR uint32_t lastTimeSync = 0;

// Maximaal NTP_POLL_ATTEMPTS * NTP_POLL_DELAY_MS wachten op een antwoord.
constexpr int      NTP_POLL_ATTEMPTS = 30;
constexpr uint32_t NTP_POLL_DELAY_MS = 500;

/*
Rekent de opgelopen klokdrift uit en corrigeert daarmee de timestamps van
alle metingen sinds de vorige synchronisatie.

De klok werd bij de vorige sync op de echte tijd gezet, dus 'lastTimeSync' is
zowel de echte als de gemeten tijd op dat moment: een exact anker. Loopt de
klok daarna weg, dan is die afwijking over het interval vrijwel lineair
opgebouwd. Eén schaalfactor over het hele interval haalt hem er dus uit:

    gecorrigeerd = anker + (gemeten - anker) * (echt verstreken / gemeten verstreken)

  driftedNow = wat de oude, weggelopen klok nu zou aanwijzen
  trueNow    = wat NTP zegt dat het nu is
*/
static void applyDriftCorrection(uint32_t driftedNow, uint32_t trueNow)
{
    if (lastTimeSync == 0)
    {
        // Eerste sync na een koude start: geen anker om tussen te
        // interpoleren. De metingen van vóór deze sync hebben geen bruikbare
        // tijd en worden bij het uploaden al afgewezen.
        return;
    }

    if (driftedNow <= lastTimeSync)
    {
        outputWarning("CLOCK",
            "Clock did not advance since last sync, drift correction skipped.");
        return;
    }

    const int32_t  correction = (int32_t)(trueNow - driftedNow);
    const uint32_t elapsed    = driftedNow - lastTimeSync;
    const float    ppm        = (float)correction * 1000000.0f / (float)elapsed;

    outputInfo("CLOCK",
        "Clock drift " + String(correction) + " s over " + String(elapsed) +
        " s (" + String(ppm, 0) + " ppm)");

    if (correction == 0) return;   // niets te corrigeren, geen flash-writes

    const uint32_t count =
        correctDriftedTimestamps(lastTimeSync, driftedNow, trueNow);

    if (count > 0)
    {
        outputInfo("CLOCK",
            "Drift correction applied to " + String(count) + " measurement(s)");
    }
}

bool syncTime()
{
    outputInfo("CLOCK","Synchronizing time with NTP...");

    // Stand van de (mogelijk weggelopen) klok vlak vóór de sync.
    const uint32_t beforeSync = getTimestamp();
    const uint32_t pollStart  = millis();

    // Status wissen: een COMPLETED die van een eerdere poging is blijven
    // staan zou anders meteen als succes gelezen worden.
    sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);

    //Use only UTC:
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");

    outputInfo("CLOCK","Waiting for NTP time...");

    // getLocalTime() is hier niet bruikbaar: die geeft true zodra de klok
    // plausibel is, wat na een eerdere sync meteen het geval is, ook zonder
    // netwerk. sntp_get_sync_status() meldt pas iets als er werkelijk een
    // antwoord van de server is verwerkt.
    bool synced = false;

    for (int i = 0; i < NTP_POLL_ATTEMPTS; i++)
    {
        // Let op: het uitlezen zet COMPLETED zelf weer terug naar RESET,
        // dus de status mag maar één keer per sync gelezen worden.
        if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
        {
            synced = true;
            break;
        }

        delay(NTP_POLL_DELAY_MS);
    }

    if (!synced)
    {
        outputWarning("CLOCK","NTP synchronization failed.");
        return false;
    }

    const uint32_t trueNow = getTimestamp();

    // Tijdens het wachten liep de klok gewoon door; die seconden zijn geen
    // drift. millis() komt van het kristal en is dus wél betrouwbaar.
    const uint32_t pollSeconds = (millis() - pollStart + 500) / 1000;
    const uint32_t driftedNow  = beforeSync + pollSeconds;

    applyDriftCorrection(driftedNow, trueNow);

    lastTimeSync = trueNow;

    outputInfo("CLOCK","Time synchronized. Unix time: " + String(lastTimeSync));
    return true;
}

uint32_t getUnixTime()
{
    time_t now;
    time(&now);

    return (uint32_t)now;
}

bool isTimeValid()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    
    // Unix timestamps voor 2020+ zijn groter dan dit
    return tv.tv_sec > 1577836800;
}

uint32_t getTimestamp()
{
    time_t now;
    time(&now);
    return (uint32_t)now;
}

void readTime(DataPoint& data)
{
    data.timestamp = getTimestamp();
    data.time_valid = isTimeValid();
    data.seconds_since_sync = data.timestamp - lastTimeSync;
}
