#include "wifi_radio.h"

#include "gemma_radio.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "wifi_provisioning/manager.h"
#include "wifi_provisioning/scheme_ble.h"

#include "protocomm_security.h"

/* Phone setup is the Espressif ESP BLE Provisioning app, security 1.
 * The BLE service UUID is the one that app scans for. The proof of
 * possession is printed here and drawn on the panel until credentials
 * are stored. Wi-Fi STA is stopped for the whole wake ritual. */

static const char *TAG = "radio";
static gemma_prov_t s_prov;
static char s_pop[8];
static char s_name[16];
static char s_ip[20] = "0.0.0.0";
static uint8_t s_uuid[16] = {
    0xb4, 0xdf, 0x5a, 0x1c, 0x3f, 0x6b, 0xf4, 0xbf,
    0xea, 0x4a, 0x82, 0x03, 0x04, 0x90, 0x1a, 0x02,
};

static volatile int s_got_ip;
static volatile int s_fail;
static volatile int s_prov_end;
static volatile int s_online;
static volatile int s_sta_up;
static volatile int s_ignore_disc;
static int s_mgr_owns;
static int s_wifi_running;
static int s_want_connect;

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_PROV_EVENT) {
        if (id == WIFI_PROV_START) {
            ESP_LOGI(TAG, "BLE provisioning started");
        } else if (id == WIFI_PROV_CRED_RECV) {
            wifi_sta_config_t *sta = data;
            ESP_LOGI(TAG, "credentials for SSID %s", (const char *)sta->ssid);
        } else if (id == WIFI_PROV_CRED_FAIL) {
            ESP_LOGW(TAG, "provisioning join failed");
            wifi_prov_mgr_reset_sm_state_on_failure();
        } else if (id == WIFI_PROV_CRED_SUCCESS) {
            ESP_LOGI(TAG, "provisioning succeeded");
        } else if (id == WIFI_PROV_END) {
            s_prov_end = 1;
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        s_sta_up = 1;
        s_wifi_running = 1;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
        s_sta_up = 0;
        s_online = 0;
        s_wifi_running = 0;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_online = 0;
        if (!s_ignore_disc && !s_mgr_owns) {
            s_fail = 1;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_online = 1;
        s_got_ip = 1;
        ESP_LOGI(TAG, "wifi ip %s", s_ip);
    } else if (base == PROTOCOMM_SECURITY_SESSION_EVENT) {
        if (id == PROTOCOMM_SECURITY_SESSION_CREDENTIALS_MISMATCH) {
            ESP_LOGW(TAG, "wrong proof of possession");
        }
    }
}

static void start_ble_provisioning(void)
{
    wifi_prov_security1_params_t *pop = s_pop;
    wifi_prov_scheme_ble_set_service_uuid(s_uuid);
    ESP_ERROR_CHECK(wifi_prov_mgr_start_provisioning(WIFI_PROV_SECURITY_1, pop, s_name, NULL));
}

void radio_init(void)
{
    uint8_t mac[6] = {0};
    bool provisioned = false;
    wifi_prov_mgr_config_t cfg = {
        .scheme = wifi_prov_scheme_ble,
        .scheme_event_handler = WIFI_PROV_SCHEME_BLE_EVENT_HANDLER_FREE_BTDM,
        .wifi_prov_conn_cfg = {
            .wifi_conn_attempts = 5,
        },
    };
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t wifi = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi));
    ESP_ERROR_CHECK(esp_wifi_get_mac(WIFI_IF_STA, mac));
    gemma_pop_from_mac(mac, s_pop);
    gemma_prov_service_name(mac, s_name);
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_PROV_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(PROTOCOMM_SECURITY_SESSION_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL));
    ESP_ERROR_CHECK(wifi_prov_mgr_init(cfg));
    ESP_ERROR_CHECK(wifi_prov_mgr_is_provisioned(&provisioned));
    printf("wifi name %s security 1 pop %s\n", s_name, s_pop);
    printf("ESP BLE Provisioning: BLE, Security 1, proof of possession %s\n", s_pop);
    if (provisioned) {
        wifi_prov_mgr_deinit();
        s_mgr_owns = 0;
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        gemma_prov_init(&s_prov, 1);
        ESP_LOGI(TAG, "wifi credentials in NVS");
    } else {
        s_mgr_owns = 1;
        gemma_prov_init(&s_prov, 0);
        start_ble_provisioning();
        ESP_LOGI(TAG, "waiting for the phone app");
    }
}

static void apply_quiet(int quiet)
{
    esp_err_t err;
    if (quiet && s_wifi_running) {
        s_ignore_disc = 1;
        s_wifi_running = 0;
        s_sta_up = 0;
        s_online = 0;
        esp_wifi_stop();
        return;
    }
    if (!quiet && !s_wifi_running && (s_prov.provisioned || s_mgr_owns)) {
        s_ignore_disc = 0;
        s_wifi_running = 1;
        err = esp_wifi_start();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            s_wifi_running = 0;
            ESP_LOGW(TAG, "wifi start %s", esp_err_to_name(err));
        }
    }
}

void radio_poll(int quiet, uint32_t dt_ms)
{
    int event = GEMMA_PROV_EV_NONE;
    int want;
    if (s_prov_end) {
        bool provisioned = false;
        s_prov_end = 0;
        wifi_prov_mgr_is_provisioned(&provisioned);
        wifi_prov_mgr_deinit();
        s_mgr_owns = 0;
        gemma_prov_init(&s_prov, provisioned ? 1 : 0);
        if (provisioned) {
            esp_wifi_set_mode(WIFI_MODE_STA);
        } else {
            /* Join failed hard enough to end the session. Advertise again. */
            wifi_prov_mgr_config_t cfg = {
                .scheme = wifi_prov_scheme_ble,
                .scheme_event_handler = WIFI_PROV_SCHEME_BLE_EVENT_HANDLER_FREE_BTDM,
            };
            if (wifi_prov_mgr_init(cfg) == ESP_OK) {
                s_mgr_owns = 1;
                start_ble_provisioning();
            }
        }
    }
    apply_quiet(quiet);
    if (s_got_ip) {
        s_got_ip = 0;
        event = GEMMA_PROV_EV_GOT_IP;
    } else if (s_fail) {
        s_fail = 0;
        event = GEMMA_PROV_EV_FAIL;
    }
    if (s_mgr_owns) {
        return;
    }
    want = gemma_prov_step(&s_prov, dt_ms, quiet, event);
    if (want) {
        s_want_connect = 1;
    }
    if (!quiet && s_sta_up && s_want_connect) {
        s_want_connect = 0;
        esp_wifi_connect();
    }
}

void radio_status(void)
{
    wifi_ap_record_t ap;
    int rssi = 0;
    int have = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    if (have) {
        rssi = ap.rssi;
    }
    printf("wifi state %s provisioned %d online %d ip %s rssi %d pop %s name %s\n",
           gemma_prov_state_name(s_prov.state), s_prov.provisioned, s_online ? 1 : 0, s_ip,
           have ? rssi : 0, s_pop, s_name);
}

void radio_reset(void)
{
    printf("wifi reset: clearing credentials and rebooting into provisioning\n");
    s_ignore_disc = 1;
    esp_wifi_stop();
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_wifi_restore();
    esp_restart();
}

int radio_online(void)
{
    return s_online ? 1 : 0;
}

int radio_show_pop(void)
{
    return s_mgr_owns ? 1 : 0;
}

const char *radio_pop(void)
{
    return s_pop;
}

const char *radio_service_name(void)
{
    return s_name;
}

const char *radio_ip(void)
{
    return s_ip;
}

const char *radio_prov_state(void)
{
    return gemma_prov_state_name(s_prov.state);
}
