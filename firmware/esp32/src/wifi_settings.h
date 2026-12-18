#ifndef PINBALL_WIFI_SETTINGS_H
#define PINBALL_WIFI_SETTINGS_H
#include <stdint.h>
#include <string.h>

struct WifiSettings {
    uint32_t magic;
    char ssid[33];
    char password[65];
};
constexpr uint32_t wifi_settings_magic = 0x57494631U;

inline bool wifi_password_valid(const char *password)
{
    const size_t length = strlen(password);
    if (length == 0 || (length >= 8 && length <= 63)) {
        return true;
    }
    if (length != 64) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        const char c = password[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
            return false;
        }
    }
    return true;
}

inline bool wifi_settings_valid(const WifiSettings &settings)
{
    return settings.magic == wifi_settings_magic && settings.ssid[0] != '\0' &&
        memchr(settings.ssid, '\0', sizeof settings.ssid) != nullptr &&
        memchr(settings.password, '\0', sizeof settings.password) != nullptr &&
        wifi_password_valid(settings.password);
}
#endif
