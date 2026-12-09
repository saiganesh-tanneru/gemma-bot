#include "gemma_radio.h"

#include <stdio.h>
#include <string.h>

void gemma_prov_init(gemma_prov_t *p, int provisioned)
{
    memset(p, 0, sizeof(*p));
    p->provisioned = provisioned ? 1 : 0;
    p->backoff_ms = GEMMA_WIFI_BACKOFF_START_MS;
    if (p->provisioned) {
        p->state = GEMMA_PROV_CONNECTING;
        p->pending_connect = 1;
    } else {
        p->state = GEMMA_PROV_ADVERTISING;
    }
}

void gemma_prov_reset(gemma_prov_t *p)
{
    gemma_prov_init(p, 0);
}

const char *gemma_prov_state_name(gemma_prov_state_t state)
{
    switch (state) {
    case GEMMA_PROV_ADVERTISING: return "ADVERTISING";
    case GEMMA_PROV_CONNECTING: return "CONNECTING";
    case GEMMA_PROV_ONLINE: return "ONLINE";
    case GEMMA_PROV_BACKOFF: return "BACKOFF";
    default: return "UNKNOWN";
    }
}

int gemma_prov_step(gemma_prov_t *p, uint32_t dt_ms, int quiet,     int event)
{
    int entered_backoff = 0;
    if (event == GEMMA_PROV_EV_CRED) {
        p->provisioned = 1;
        p->state = GEMMA_PROV_CONNECTING;
        p->pending_connect = 1;
        p->fail_streak = 0;
        p->backoff_ms = GEMMA_WIFI_BACKOFF_START_MS;
        p->wait_ms = 0;
    } else if (event == GEMMA_PROV_EV_GOT_IP) {
        p->provisioned = 1;
        p->state = GEMMA_PROV_ONLINE;
        p->pending_connect = 0;
        p->fail_streak = 0;
        p->backoff_ms = GEMMA_WIFI_BACKOFF_START_MS;
        p->wait_ms = 0;
    } else if (event == GEMMA_PROV_EV_FAIL && p->provisioned) {
        int shift;
        p->fail_streak++;
        shift = p->fail_streak;
        if (shift > 7) {
            shift = 7;
        }
        p->backoff_ms = GEMMA_WIFI_BACKOFF_START_MS << (shift - 1);
        if (p->backoff_ms > GEMMA_WIFI_BACKOFF_MAX_MS) {
            p->backoff_ms = GEMMA_WIFI_BACKOFF_MAX_MS;
        }
        p->state = GEMMA_PROV_BACKOFF;
        p->wait_ms = 0;
        p->pending_connect = 0;
        entered_backoff = 1;
    }

    if (quiet) {
        if (p->state == GEMMA_PROV_ONLINE) {
            /* The link is dropped for the ritual. Rejoin when it is quiet again. */
            p->state = GEMMA_PROV_CONNECTING;
            p->pending_connect = 1;
        }
        if (p->pending_connect || p->state == GEMMA_PROV_BACKOFF || p->state == GEMMA_PROV_CONNECTING) {
            p->suppressed++;
        }
        return 0;
    }

    if (p->state == GEMMA_PROV_BACKOFF && !entered_backoff) {
        p->wait_ms += dt_ms;
        if (p->wait_ms >= p->backoff_ms) {
            p->state = GEMMA_PROV_CONNECTING;
            p->pending_connect = 1;
            p->wait_ms = 0;
        }
    }

    if (p->pending_connect && p->state == GEMMA_PROV_CONNECTING) {
        p->pending_connect = 0;
        p->connect_requests++;
        return 1;
    }
    return 0;
}

void gemma_pop_from_mac(const uint8_t mac[6], char out[7])
{
    snprintf(out, 7, "%02x%02x%02x",
             (unsigned)(mac[0] ^ mac[3]),
             (unsigned)(mac[1] ^ mac[4]),
             (unsigned)(mac[2] ^ mac[5]));
}

void gemma_prov_service_name(const uint8_t mac[6], char out[16])
{
    snprintf(out, 16, "PROV_%02X%02X%02X", mac[3], mac[4], mac[5]);
}

int gemma_on_power(int override, int vbus_in, int charging_bit)
{
    if (override > 0) {
        return 1;
    }
    return (vbus_in || charging_bit) ? 1 : 0;
}

const char *gemma_ota_refuse_reason(gemma_state_t state, int on_power)
{
    if (!on_power) {
        return "on battery";
    }
    if (gemma_in_ritual(state)) {
        return "in the wake ritual";
    }
    if (state == G_SLEEP || state == G_CHARGING || state == G_BOOT || state == G_DROWSY) {
        return "asleep";
    }
    if (state != G_IDLE && state != G_DIZZY) {
        return "not awake";
    }
    return NULL;
}

int gemma_ota_allowed(gemma_state_t state, int on_power)
{
    return gemma_ota_refuse_reason(state, on_power) == NULL;
}

static int parse_ver(const char *s, int out[3])
{
    int i;
    if (!s || !s[0]) {
        return 0;
    }
    if (s[0] == 'v' || s[0] == 'V') {
        s++;
    }
    out[0] = out[1] = out[2] = 0;
    for (i = 0; i < 3; i++) {
        int v = 0;
        if (*s < '0' || *s > '9') {
            return 0;
        }
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (*s - '0');
            if (v > 1000000) {
                return 0;
            }
            s++;
        }
        out[i] = v;
        if (i < 2 && *s == '.') {
            s++;
            continue;
        }
        break;
    }
    if (*s == 0 || *s == '-' || *s == '+') {
        return 1;
    }
    return 0;
}

int gemma_version_newer(const char *current, const char *remote)
{
    int a[3];
    int b[3];
    int i;
    if (!parse_ver(current, a) || !parse_ver(remote, b)) {
        return 0;
    }
    for (i = 0; i < 3; i++) {
        if (b[i] > a[i]) {
            return 1;
        }
        if (b[i] < a[i]) {
            return 0;
        }
    }
    return 0;
}

int gemma_url_is_https(const char *url)
{
    return url && strncmp(url, "https://", 8) == 0 && url[8] != 0;
}

int gemma_sha256_hex_ok(const char *sha)
{
    size_t i;
    size_t n;
    if (!sha) {
        return 0;
    }
    n = strlen(sha);
    if (n != 64) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = sha[i];
        int hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) {
            return 0;
        }
    }
    return 1;
}

static int json_string(const char *json, const char *key, char *out, size_t out_len)
{
    char pat[40];
    const char *p;
    size_t i = 0;
    if (out_len == 0) {
        return 0;
    }
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (!p) {
        return 0;
    }
    p += strlen(pat);
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') {
        p++;
    }
    if (*p != ':') {
        return 0;
    }
    p++;
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') {
        p++;
    }
    if (*p != '"') {
        return 0;
    }
    p++;
    while (*p && *p != '"') {
        if (i + 1 >= out_len) {
            return 0;
        }
        out[i++] = *p++;
    }
    if (*p != '"') {
        return 0;
    }
    out[i] = 0;
    return 1;
}

int gemma_manifest_parse(const char *json, char *version, size_t version_len,
                         char *url, size_t url_len, char *sha256, size_t sha_len)
{
    if (!json || !version || !url || !sha256) {
        return 0;
    }
    version[0] = 0;
    url[0] = 0;
    sha256[0] = 0;
    if (!json_string(json, "version", version, version_len)) {
        return 0;
    }
    if (!json_string(json, "url", url, url_len)) {
        return 0;
    }
    if (!json_string(json, "sha256", sha256, sha_len)) {
        return 0;
    }
    if (!version[0] || !gemma_url_is_https(url) || !gemma_sha256_hex_ok(sha256)) {
        return 0;
    }
    return 1;
}

int gemma_boot_is_healthy(uint32_t uptime_ms, int init_ok, int fault)
{
    if (!init_ok || fault) {
        return 0;
    }
    return uptime_ms >= GEMMA_OTA_HEALTH_MS;
}
