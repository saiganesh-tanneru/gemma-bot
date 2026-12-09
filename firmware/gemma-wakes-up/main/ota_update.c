#include "ota_update.h"

#include "gemma_nvs.h"
#include "gemma_radio.h"

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

/* Updates run on their own task so the face loop is not blocked on TLS.
 * The main loop sets the gate every tick. A ritual, sleep, or battery
 * pull aborts a download before esp_https_ota_finish. */

static const char *TAG = "ota";
static volatile int s_gate;
static volatile int s_job;
static volatile int s_fault;
static int s_marked;
static TaskHandle_t s_task;
static char s_body[1600];
static int s_body_len;

static esp_err_t http_event(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0) {
        int room = (int)sizeof(s_body) - 1 - s_body_len;
        int n = evt->data_len;
        if (n > room) {
            n = room;
        }
        if (n > 0) {
            memcpy(s_body + s_body_len, evt->data, (size_t)n);
            s_body_len += n;
            s_body[s_body_len] = 0;
        }
    }
    return ESP_OK;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int sha_equal(const uint8_t dig[32], const char *hex)
{
    int i;
    for (i = 0; i < 32; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0 || dig[i] != (uint8_t)((hi << 4) | lo)) {
            return 0;
        }
    }
    return 1;
}

static int sha256_partition(const esp_partition_t *part, size_t len, uint8_t out[32])
{
    mbedtls_sha256_context ctx;
    uint8_t buf[1024];
    size_t off = 0;
    if (!part || len == 0 || len > part->size) {
        return -1;
    }
    mbedtls_sha256_init(&ctx);
    if (mbedtls_sha256_starts(&ctx, 0) != 0) {
        mbedtls_sha256_free(&ctx);
        return -1;
    }
    while (off < len) {
        size_t n = len - off;
        if (n > sizeof(buf)) {
            n = sizeof(buf);
        }
        if (esp_partition_read(part, off, buf, n) != ESP_OK) {
            mbedtls_sha256_free(&ctx);
            return -1;
        }
        if (mbedtls_sha256_update(&ctx, buf, n) != 0) {
            mbedtls_sha256_free(&ctx);
            return -1;
        }
        off += n;
    }
    if (mbedtls_sha256_finish(&ctx, out) != 0) {
        mbedtls_sha256_free(&ctx);
        return -1;
    }
    mbedtls_sha256_free(&ctx);
    return 0;
}

const char *ota_version(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    return app ? app->version : "0";
}

void ota_set_gate(int allowed)
{
    s_gate = allowed ? 1 : 0;
}

void ota_request(int apply)
{
    if (!s_task) {
        printf("ota refused: task not running\n");
        return;
    }
    s_job = apply ? 2 : 1;
    xTaskNotifyGive(s_task);
}

static int fetch_manifest(const char *url, char *version, char *bin_url, char *sha)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = http_event,
        .timeout_ms = 20000,
        .max_redirection_count = 8,
        .buffer_size = 1024,
    };
    esp_http_client_handle_t client;
    esp_err_t err;
    int status;
    s_body_len = 0;
    s_body[0] = 0;
    client = esp_http_client_init(&cfg);
    if (!client) {
        printf("ota manifest: http init failed\n");
        return 0;
    }
    err = esp_http_client_perform(client);
    status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200) {
        printf("ota manifest: http %d (%s)\n", status, esp_err_to_name(err));
        return 0;
    }
    if (!gemma_manifest_parse(s_body, version, 32, bin_url, 320, sha, 80)) {
        printf("ota manifest: need version, https url, and 64-digit sha256\n");
        return 0;
    }
    return 1;
}

static void apply_image(const char *version, const char *bin_url, const char *sha)
{
    esp_http_client_config_t http = {
        .url = bin_url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 60000,
        .max_redirection_count = 8,
        .buffer_size = 2048,
        .keep_alive_enable = true,
    };
    esp_https_ota_config_t cfg = {
        .http_config = &http,
        .bulk_flash_erase = true,
    };
    esp_https_ota_handle_t handle = NULL;
    esp_app_desc_t img;
    const esp_partition_t *part;
    uint8_t dig[32];
    int image_len;
    esp_err_t err;
    if (!s_gate) {
        printf("ota aborted before download\n");
        return;
    }
    printf("ota downloading %s\n", bin_url);
    err = esp_https_ota_begin(&cfg, &handle);
    if (err != ESP_OK) {
        printf("ota begin failed: %s\n", esp_err_to_name(err));
        return;
    }
    if (esp_https_ota_get_img_desc(handle, &img) != ESP_OK) {
        printf("ota image header unreadable\n");
        esp_https_ota_abort(handle);
        return;
    }
    if (strcmp(img.project_name, "gemma-wakes-up") != 0) {
        printf("ota refused: image project is %s\n", img.project_name);
        esp_https_ota_abort(handle);
        return;
    }
    if (strcmp(img.version, version) != 0) {
        printf("ota refused: bin %s does not match manifest %s\n", img.version, version);
        esp_https_ota_abort(handle);
        return;
    }
    if (!gemma_version_newer(ota_version(), img.version)) {
        printf("ota refused: %s is not newer than %s\n", img.version, ota_version());
        esp_https_ota_abort(handle);
        return;
    }
    while (1) {
        if (!s_gate) {
            printf("ota aborted: no longer awake on power\n");
            esp_https_ota_abort(handle);
            return;
        }
        err = esp_https_ota_perform(handle);
        if (err == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
            continue;
        }
        break;
    }
    if (err != ESP_OK || !esp_https_ota_is_complete_data_received(handle)) {
        printf("ota download failed: %s\n", esp_err_to_name(err));
        esp_https_ota_abort(handle);
        return;
    }
    image_len = esp_https_ota_get_image_len_read(handle);
    part = esp_ota_get_next_update_partition(NULL);
    if (image_len <= 0 || sha256_partition(part, (size_t)image_len, dig) != 0 || !sha_equal(dig, sha)) {
        printf("ota sha256 mismatch; not booting this image\n");
        esp_https_ota_abort(handle);
        return;
    }
    printf("ota sha256 ok (%d bytes)\n", image_len);
    gemma_nvs_set_ota_expect(sha, (uint32_t)image_len);
    err = esp_https_ota_finish(handle);
    if (err != ESP_OK) {
        printf("ota finish failed: %s\n", esp_err_to_name(err));
        gemma_nvs_clear_ota_expect();
        return;
    }
    printf("ota staged %s; rebooting\n", img.version);
    esp_restart();
}

static void ota_task(void *arg)
{
    char version[32];
    char bin_url[320];
    char sha[80];
    char manifest[184];
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int job = s_job;
        if (!s_gate) {
            printf("ota refused: not awake on power\n");
            continue;
        }
        if (!gemma_nvs_get_url(manifest, sizeof(manifest)) || !gemma_url_is_https(manifest)) {
            printf("ota refused: manifest url must be https\n");
            continue;
        }
        printf("ota check %s (running %s)\n", manifest, ota_version());
        if (!fetch_manifest(manifest, version, bin_url, sha)) {
            continue;
        }
        if (!gemma_version_newer(ota_version(), version)) {
            printf("ota manifest %s current %s (already current)\n", version, ota_version());
            continue;
        }
        printf("ota manifest %s current %s (update available)\n", version, ota_version());
        if (job == 2) {
            apply_image(version, bin_url, sha);
        }
    }
}

void ota_init(void)
{
    char sha[80];
    uint32_t len = 0;
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY && gemma_nvs_get_ota_expect(sha, sizeof(sha), &len)) {
        uint8_t dig[32];
        if (sha256_partition(running, len, dig) != 0 || !sha_equal(dig, sha)) {
            printf("ota sha256 mismatch on boot; rolling back\n");
            esp_ota_mark_app_invalid_rollback_and_reboot();
        }
        printf("ota pending image sha256 ok\n");
    }
    if (xTaskCreate(ota_task, "ota", 12288, NULL, 2, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "ota task not created");
        s_task = NULL;
    }
    ESP_LOGI(TAG, "firmware %s", ota_version());
}

void ota_poll_health(uint32_t uptime_ms, int init_ok)
{
    const esp_partition_t *running;
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (s_marked || !gemma_boot_is_healthy(uptime_ms, init_ok, s_fault)) {
        return;
    }
    running = esp_ota_get_running_partition();
    if (running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
            gemma_nvs_clear_ota_expect();
            printf("ota image marked valid\n");
            ESP_LOGI(TAG, "rollback cancelled");
        }
    }
    s_marked = 1;
}
