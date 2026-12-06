#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gemma_ritual.h"

/* Host-testable Wi-Fi provisioning policy and OTA gates.
 * The ESP-IDF calls live in main/. This file only decides. */

#define GEMMA_OTA_HEALTH_MS 15000u
#define GEMMA_WIFI_BACKOFF_START_MS 1000u
#define GEMMA_WIFI_BACKOFF_MAX_MS 60000u

typedef enum {
    GEMMA_PROV_ADVERTISING = 0,
    GEMMA_PROV_CONNECTING,
    GEMMA_PROV_ONLINE,
    GEMMA_PROV_BACKOFF
} gemma_prov_state_t;

typedef enum {
    GEMMA_PROV_EV_NONE = 0,
    GEMMA_PROV_EV_GOT_IP,
    GEMMA_PROV_EV_FAIL,
    GEMMA_PROV_EV_CRED
} gemma_prov_ev_t;

typedef struct {
    gemma_prov_state_t state;
    int provisioned;
    int fail_streak;
    uint32_t backoff_ms;
    uint32_t wait_ms;
    int pending_connect;
    int suppressed;
    int connect_requests;
} gemma_prov_t;

void gemma_prov_init(gemma_prov_t *p, int provisioned);
void gemma_prov_reset(gemma_prov_t *p);

/* quiet: non-zero during the wake ritual and boot sleep. No STA join then.
 * Returns 1 when the caller should call esp_wifi_connect once. */
int gemma_prov_step(gemma_prov_t *p, uint32_t dt_ms, int quiet, int event);

const char *gemma_prov_state_name(gemma_prov_state_t state);

/* PoP is not the BLE name. Name is PROV_ + the last three MAC bytes.
 * PoP is the xor of the two halves, six lowercase hex digits. */
void gemma_pop_from_mac(const uint8_t mac[6], char out[7]);
void gemma_prov_service_name(const uint8_t mac[6], char out[16]);

/* on_power: override > 0 forces dock power. Otherwise the AXP pins. */
int gemma_on_power(int override, int vbus_in, int charging_bit);

/* Awake (idle or dizzy) and on power. Never mid-ritual, asleep, or on battery. */
int gemma_ota_allowed(gemma_state_t state, int on_power);
const char *gemma_ota_refuse_reason(gemma_state_t state, int on_power);

int gemma_version_newer(const char *current, const char *remote);
int gemma_url_is_https(const char *url);
int gemma_sha256_hex_ok(const char *sha);

/* Requires version, an https url, and a 64-digit sha256. Returns 1 on success. */
int gemma_manifest_parse(const char *json, char *version, size_t version_len,
                         char *url, size_t url_len, char *sha256, size_t sha_len);

/* Mark the new image valid only after this is true. fault or a failed init never qualifies. */
int gemma_boot_is_healthy(uint32_t uptime_ms, int init_ok, int fault);
