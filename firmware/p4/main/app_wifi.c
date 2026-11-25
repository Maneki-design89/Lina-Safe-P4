/* SPDX-FileCopyrightText: 2022-2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include "rom/ets_sys.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "lwip/ip_addr.h"

#ifdef LINA_LOCAL_WIFI_SECRETS
#include "secrets.h"

#if defined(LINA_WIFI_SSID) != defined(LINA_WIFI_PASSWORD)
#error "Define LINA_WIFI_SSID and LINA_WIFI_PASSWORD together in main/secrets.h"
#endif
#if defined(LINA_WIFI_AP_SSID) != defined(LINA_WIFI_AP_PASSWORD)
#error "Define LINA_WIFI_AP_SSID and LINA_WIFI_AP_PASSWORD together in main/secrets.h"
#endif
#endif

#ifndef LINA_WIFI_SSID
#define LINA_WIFI_SSID CONFIG_ESP_WIFI_SSID
#define LINA_WIFI_PASSWORD CONFIG_ESP_WIFI_PASSWORD
#endif
#ifndef LINA_WIFI_AP_SSID
#define LINA_WIFI_AP_SSID CONFIG_ESP_WIFI_SOFTAP_SSID
#define LINA_WIFI_AP_PASSWORD CONFIG_ESP_WIFI_SOFTAP_PASSWORD
#endif

#define EXAMPLE_MAX_STA_CONN       CONFIG_ESP_WIFI_SOFTAP_MAX_STA
#define EXAMPLE_IP_ADDR            CONFIG_SERVER_IP
#define EXAMPLE_ESP_WIFI_AP_CHANNEL CONFIG_ESP_WIFI_AP_CHANNEL

static const char *TAG = "app_wifi";
/* LINA_P4_V02R1: AP at boot, STA-only after router IP; fallback AP on lost IP.
 * State updates exclusively through the default ESP event loop. Timer only posts events.
 * This code does not alter the WLAN companion firmware or board SDK settings.
 */
#include "esp_timer.h"
#include "esp_event.h"
ESP_EVENT_DEFINE_BASE(LINA_WIFI_TICK);
#define LINA_WIFI_TICK_ID 1
static bool lina_sta_has_ip = false;
static bool lina_sta_configured = false;
static bool lina_sta_connecting = false;
static bool lina_sta_associated = false;
static unsigned lina_wait_ticks = 0;
static esp_timer_handle_t lina_retry_timer = NULL;

/* Called ONLY from the default event loop. Never from an esp_timer callback. */
static void lina_set_fallback_ap(bool enable)
{
    wifi_mode_t current = WIFI_MODE_NULL;
    esp_err_t rc = esp_wifi_get_mode(&current);
    if (rc != ESP_OK) {
        ESP_LOGW(TAG, "LINA: mode read failed: %s", esp_err_to_name(rc));
        return;
    }
    wifi_mode_t wanted = enable ? WIFI_MODE_APSTA : WIFI_MODE_STA;
    if (current == wanted) return;
    rc = esp_wifi_set_mode(wanted);
    if (rc == ESP_OK) ESP_LOGI(TAG, "LINA: mode %s", enable ? "AP+STA fallback" : "STA-only");
    else ESP_LOGW(TAG, "LINA: mode switch %s failed: %s",
                  enable ? "AP+STA" : "STA", esp_err_to_name(rc));
}

static void lina_try_connect(void)
{
    if (!lina_sta_configured || lina_sta_has_ip || lina_sta_connecting || lina_sta_associated) return;
    esp_err_t rc = esp_wifi_connect();
    if (rc == ESP_OK) {
        lina_sta_connecting = true;
        lina_wait_ticks = 0;
    } else if (rc != ESP_ERR_WIFI_CONN) {
        ESP_LOGW(TAG, "LINA: STA connect failed: %s", esp_err_to_name(rc));
    }
}

static void lina_retry_cb(void *arg)
{
    (void)arg;
    /* No WiFi driver operation or shared state read in timer context. */
    esp_err_t rc = esp_event_post(LINA_WIFI_TICK, LINA_WIFI_TICK_ID, NULL, 0, 0);
    if (rc != ESP_OK) ESP_LOGW(TAG, "LINA: retry event dropped: %s", esp_err_to_name(rc));
}


/* LINA retry handled by ESP timer */

static void event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        lina_try_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_CONNECTED) {
        lina_sta_connecting = false;
        lina_sta_associated = true;
        lina_wait_ticks = 0;
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        lina_sta_has_ip = false;
        lina_sta_connecting = false;
        lina_sta_associated = false;
        lina_wait_ticks = 0;
        if (lina_sta_configured) lina_set_fallback_ap(true);
        ESP_LOGW(TAG, "LINA: router disconnected, fallback AP requested");
        /* Reconnect on next timer tick; don't recursively call connect in event callback. */
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *)event_data;
        ESP_LOGI(TAG, "station " MACSTR " join, AID=%d", MAC2STR(e->mac), e->aid);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *e = (wifi_event_ap_stadisconnected_t *)event_data;
        ESP_LOGI(TAG, "station " MACSTR " leave, AID=%d", MAC2STR(e->mac), e->aid);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_LOST_IP) {
        lina_sta_has_ip = false;
        lina_sta_connecting = false;
        lina_sta_associated = false;
        lina_wait_ticks = 0;
        if (lina_sta_configured) lina_set_fallback_ap(true);
        ESP_LOGW(TAG, "LINA: router IP lost, fallback AP requested");
        esp_err_t rc = esp_wifi_disconnect();
        if (rc != ESP_OK) ESP_LOGW(TAG, "LINA: disconnect: %s", esp_err_to_name(rc));
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)event_data;
        lina_sta_has_ip = true;
        lina_sta_connecting = false;
        lina_sta_associated = true;
        lina_wait_ticks = 0;
        ESP_LOGI(TAG, "LINA: router IP: " IPSTR, IP2STR(&e->ip_info.ip));
        /* If ESP-Hosted rejects mode change, next tick retries it. */
        lina_set_fallback_ap(false);
    } else if (event_base == LINA_WIFI_TICK && event_id == LINA_WIFI_TICK_ID) {
        if (!lina_sta_configured) return;
        if (lina_sta_has_ip) {
            lina_set_fallback_ap(false);
            return;
        }
        lina_set_fallback_ap(true);
        if (lina_sta_connecting || lina_sta_associated) {
            if (++lina_wait_ticks >= 6) {
                ESP_LOGW(TAG, "LINA: STA connect/IP timeout; reset association");
                lina_sta_connecting = false;
                lina_sta_associated = false;
                lina_wait_ticks = 0;
                esp_err_t rc = esp_wifi_disconnect();
                if (rc != ESP_OK) ESP_LOGW(TAG, "LINA: timed disconnect: %s", esp_err_to_name(rc));
            }
        } else {
            lina_try_connect();
        }
    }
}

void wifi_init_softap(esp_netif_t *wifi_netif)
{
    if (strcmp(EXAMPLE_IP_ADDR, "192.168.4.1")) {
        esp_netif_ip_info_t ip;
        memset(&ip, 0, sizeof(esp_netif_ip_info_t));
        ip.ip.addr = ipaddr_addr(EXAMPLE_IP_ADDR);
        ip.gw.addr = ipaddr_addr(EXAMPLE_IP_ADDR);
        ip.netmask.addr = ipaddr_addr("255.255.255.0");
        ESP_ERROR_CHECK(esp_netif_dhcps_stop(wifi_netif));
        ESP_ERROR_CHECK(esp_netif_set_ip_info(wifi_netif, &ip));
        ESP_ERROR_CHECK(esp_netif_dhcps_start(wifi_netif));
    }
    wifi_config_t wifi_config;
    memset(&wifi_config, 0, sizeof(wifi_config_t));
    snprintf((char *)wifi_config.ap.ssid, 32, "%s", LINA_WIFI_AP_SSID);
    wifi_config.ap.ssid_len = strlen((char *)wifi_config.ap.ssid);
    snprintf((char *)wifi_config.ap.password, 64, "%s", LINA_WIFI_AP_PASSWORD);
    wifi_config.ap.max_connection = EXAMPLE_MAX_STA_CONN;
    wifi_config.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;
    if (strlen(LINA_WIFI_AP_PASSWORD) == 0) {
        wifi_config.ap.authmode = WIFI_AUTH_OPEN;
    }
    if (EXAMPLE_ESP_WIFI_AP_CHANNEL > 0) {
        int channel = EXAMPLE_ESP_WIFI_AP_CHANNEL;
        wifi_config.ap.channel = channel;
    }

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));

    ESP_LOGI(TAG, "LINA: softAP configured (credentials hidden)");
}

void wifi_init_sta(esp_netif_t *wifi_netif)
{
    wifi_config_t wifi_config;
    memset(&wifi_config, 0, sizeof(wifi_config_t));
    snprintf((char *)wifi_config.sta.ssid, 32, "%s", LINA_WIFI_SSID);
    snprintf((char *)wifi_config.sta.password, 64, "%s", LINA_WIFI_PASSWORD);

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    ESP_LOGI(TAG, "wifi_init_sta finished.");
    ESP_LOGI(TAG, "LINA: STA configured (credentials hidden)");
}

void app_wifi_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_netif_t *wifi_ap_netif = NULL;
    esp_netif_t *wifi_sta_netif = NULL;
    lina_sta_configured = (strlen(LINA_WIFI_SSID) > 0);
    bool ap_ready = (strlen(LINA_WIFI_AP_SSID) > 0);
#ifdef LINA_LOCAL_WIFI_SECRETS
    const char *placeholder = "REDACTED_NOT_FOR_DEVICE";
    if ((lina_sta_configured &&
         (strcmp(LINA_WIFI_SSID, placeholder) == 0 || strcmp(LINA_WIFI_PASSWORD, placeholder) == 0)) ||
        (ap_ready &&
         (strcmp(LINA_WIFI_AP_SSID, placeholder) == 0 || strcmp(LINA_WIFI_AP_PASSWORD, placeholder) == 0))) {
        ESP_LOGE(TAG, "LINA: WLAN placeholders must be replaced in main/secrets.h or the local sdkconfig");
        return;
    }
#endif
    if (lina_sta_configured && !ap_ready) {
        ESP_LOGE(TAG, "LINA: fallback AP missing; WiFi init refused");
        return;
    }
    if (lina_sta_configured) {
        mode = WIFI_MODE_APSTA;
        wifi_ap_netif = esp_netif_create_default_wifi_ap();
        wifi_sta_netif = esp_netif_create_default_wifi_sta();
    } else if (ap_ready) {
        mode = WIFI_MODE_AP;
        wifi_ap_netif = esp_netif_create_default_wifi_ap();
    }
    if (mode == WIFI_MODE_NULL) {
        ESP_LOGW(TAG, "LINA: no WiFi network configured");
        return;
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t init_err = esp_wifi_init(&cfg);
    if (init_err != ESP_OK) {
        ESP_LOGE(TAG, "LINA: WLAN init failed: %s; USB remains active", esp_err_to_name(init_err));
        return;
    }
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(mode));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_FLASH));
    if (mode & WIFI_MODE_AP) wifi_init_softap(wifi_ap_netif);
    if (mode & WIFI_MODE_STA) wifi_init_sta(wifi_sta_netif);
    if (lina_sta_configured) {
        ESP_ERROR_CHECK(esp_event_handler_register(LINA_WIFI_TICK, LINA_WIFI_TICK_ID, &event_handler, NULL));
        const esp_timer_create_args_t retry_args = {
            .callback = lina_retry_cb, .arg = NULL,
            .dispatch_method = ESP_TIMER_TASK, .name = "lina_sta_retry",
        };
        ESP_ERROR_CHECK(esp_timer_create(&retry_args, &lina_retry_timer));
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    if (lina_retry_timer != NULL) {
        ESP_ERROR_CHECK(esp_timer_start_periodic(lina_retry_timer, 10 * 1000000ULL));
    }
}
