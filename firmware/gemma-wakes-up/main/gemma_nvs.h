#pragma once

#include <stddef.h>
#include <stdint.h>

/* Namespace "gemma" in the NVS partition. Wi-Fi credentials stay in the
 * IDF wifi namespace, written by wifi_provisioning. */

int gemma_nvs_get_thr(int fallback);
void gemma_nvs_set_thr(int thr);

/* Returns 1 when a URL is stored. */
int gemma_nvs_get_url(char *dst, size_t dst_len);
void gemma_nvs_set_url(const char *url);

void gemma_nvs_set_ota_expect(const char *sha_hex, uint32_t image_len);
int gemma_nvs_get_ota_expect(char *sha_hex, size_t sha_len, uint32_t *image_len);
void gemma_nvs_clear_ota_expect(void);
