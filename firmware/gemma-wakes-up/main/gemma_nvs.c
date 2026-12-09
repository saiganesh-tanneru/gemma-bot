#include "gemma_nvs.h"

#include <string.h>

#include "esp_err.h"
#include "nvs.h"

static const char *NS = "gemma";

static int open_ns(nvs_handle_t *out, nvs_open_mode_t mode)
{
    return nvs_open(NS, mode, out) == ESP_OK;
}

int gemma_nvs_get_thr(int fallback)
{
    nvs_handle_t nvs;
    uint16_t v = 0;
    if (!open_ns(&nvs, NVS_READONLY)) {
        return fallback;
    }
    if (nvs_get_u16(nvs, "ww_thr", &v) != ESP_OK) {
        nvs_close(nvs);
        return fallback;
    }
    nvs_close(nvs);
    if (v > 1000) {
        return fallback;
    }
    return (int)v;
}

void gemma_nvs_set_thr(int thr)
{
    nvs_handle_t nvs;
    if (thr < 0) {
        thr = 0;
    }
    if (thr > 1000) {
        thr = 1000;
    }
    if (!open_ns(&nvs, NVS_READWRITE)) {
        return;
    }
    nvs_set_u16(nvs, "ww_thr", (uint16_t)thr);
    nvs_commit(nvs);
    nvs_close(nvs);
}

int gemma_nvs_get_url(char *dst, size_t dst_len)
{
    nvs_handle_t nvs;
    size_t n;
    if (!dst || dst_len < 8 || !open_ns(&nvs, NVS_READONLY)) {
        return 0;
    }
    n = dst_len;
    if (nvs_get_str(nvs, "ota_url", dst, &n) != ESP_OK || dst[0] == 0) {
        nvs_close(nvs);
        dst[0] = 0;
        return 0;
    }
    nvs_close(nvs);
    return 1;
}

void gemma_nvs_set_url(const char *url)
{
    nvs_handle_t nvs;
    if (!url || !open_ns(&nvs, NVS_READWRITE)) {
        return;
    }
    nvs_set_str(nvs, "ota_url", url);
    nvs_commit(nvs);
    nvs_close(nvs);
}

void gemma_nvs_set_ota_expect(const char *sha_hex, uint32_t image_len)
{
    nvs_handle_t nvs;
    if (!sha_hex || !open_ns(&nvs, NVS_READWRITE)) {
        return;
    }
    nvs_set_str(nvs, "ota_sha", sha_hex);
    nvs_set_u32(nvs, "ota_len", image_len);
    nvs_commit(nvs);
    nvs_close(nvs);
}

int gemma_nvs_get_ota_expect(char *sha_hex, size_t sha_len, uint32_t *image_len)
{
    nvs_handle_t nvs;
    size_t n;
    uint32_t len = 0;
    if (!sha_hex || sha_len < 65 || !image_len || !open_ns(&nvs, NVS_READONLY)) {
        return 0;
    }
    n = sha_len;
    if (nvs_get_str(nvs, "ota_sha", sha_hex, &n) != ESP_OK) {
        nvs_close(nvs);
        return 0;
    }
    if (nvs_get_u32(nvs, "ota_len", &len) != ESP_OK) {
        nvs_close(nvs);
        return 0;
    }
    nvs_close(nvs);
    *image_len = len;
    return sha_hex[0] != 0 && len > 0;
}

void gemma_nvs_clear_ota_expect(void)
{
    nvs_handle_t nvs;
    if (!open_ns(&nvs, NVS_READWRITE)) {
        return;
    }
    nvs_erase_key(nvs, "ota_sha");
    nvs_erase_key(nvs, "ota_len");
    nvs_commit(nvs);
    nvs_close(nvs);
}
