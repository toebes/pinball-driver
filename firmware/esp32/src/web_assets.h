#ifndef PINBALL_WEB_ASSETS_H
#define PINBALL_WEB_ASSETS_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct WebAsset {
    const char *path;
    const char *mime;
    const uint8_t *data;
    size_t size;
    const char *etag;
};
extern const WebAsset web_assets[];
extern const char bundled_game[];
extern const size_t web_asset_count;

inline const WebAsset *find_web_asset(const char *path)
{
    if (strcmp(path, "/") == 0) {
        path = "/index.html";
    }
    for (size_t i = 0; i < web_asset_count; ++i) {
        if (strcmp(path, web_assets[i].path) == 0) {
            return &web_assets[i];
        }
    }
    return nullptr;
}
#endif
