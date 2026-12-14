#include "sleep.h"
#include "output.h"
#include "esp_sleep.h"

void deepSleepSeconds(uint32_t seconds, int WAKE_PIN)
{
    outputInfo("SLEEP","Going to deep sleep for " + String(seconds) + " seconds.");
    //enter deep sleep with wakeup logic:
    esp_deep_sleep_enable_gpio_wakeup(1ULL << WAKE_PIN,ESP_GPIO_WAKEUP_GPIO_LOW);
    Serial.flush();

    esp_sleep_enable_timer_wakeup(
        (uint64_t)seconds * 1000000ULL
    );

    esp_deep_sleep_start();
}
