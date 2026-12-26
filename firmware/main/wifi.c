/* wifi.c — station WiFi for esp32-imp (adapted from the PiDP-8 ESP32 port).
 *
 * Credentials live in NVS (namespace "wifi", keys ssid/pass); set them
 * at the imp> prompt with:  WIFI <ssid> <pass>.  No built-in defaults.
 *
 * The manager task owns all esp_wifi_connect() calls: STA_START ->
 * connect now, STA_DISCONNECTED -> wait 30 s, retry; WIFI command ->
 * apply + reconnect immediately. Boot never waits for the network.
 */

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "nvs_flash.h"
#include "nvs.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "mdns.h"

#include "platform.h"

#define EV_CONNECT   1
#define EV_RETRY     2
#define RETRY_MS     30000

static char wifi_ssid[33];
static char wifi_pass[65];
static char wifi_ip[16];
static int wifi_connected;
static int wifi_started;
static TaskHandle_t wifi_mgr;
static int mdns_up;

/* ---------------- credentials ---------------- */

static void creds_load (void)
{
nvs_handle h;

wifi_ssid[0] = 0;
wifi_pass[0] = 0;
if (nvs_open ("wifi", NVS_READONLY, &h) == ESP_OK) {
    size_t l = sizeof (wifi_ssid);
    if (nvs_get_str (h, "ssid", wifi_ssid, &l) != ESP_OK)
        wifi_ssid[0] = 0;
    l = sizeof (wifi_pass);
    if (nvs_get_str (h, "pass", wifi_pass, &l) != ESP_OK)
        wifi_pass[0] = 0;
    nvs_close (h);
    }
}

static void creds_apply (void)
{
wifi_config_t cfg;

size_t sl, pl;

memset (&cfg, 0, sizeof (cfg));
sl = strlen (wifi_ssid);
if (sl > sizeof (cfg.sta.ssid))
    sl = sizeof (cfg.sta.ssid);
memcpy (cfg.sta.ssid, wifi_ssid, sl);
pl = strlen (wifi_pass);
if (pl > sizeof (cfg.sta.password))
    pl = sizeof (cfg.sta.password);
memcpy (cfg.sta.password, wifi_pass, pl);
esp_wifi_set_config (WIFI_IF_STA, &cfg);
}

/* ---------------- events ---------------- */

static void wifi_evt (void *arg, esp_event_base_t base, int32_t id, void *data)
{
(void) arg;
if (base == WIFI_EVENT) {
    switch (id) {
    case WIFI_EVENT_STA_START:
        xTaskNotify (wifi_mgr, EV_CONNECT, eSetBits);
        break;
    case WIFI_EVENT_STA_DISCONNECTED:
        if (wifi_connected)
            console_printf ("\nwifi: connection lost - retrying\n");
        wifi_connected = 0;
        wifi_ip[0] = 0;
        xTaskNotify (wifi_mgr, EV_RETRY, eSetBits);
        break;
    default:
        break;
    }
    }
else if (base == IP_EVENT) {
    if (id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *) data;
        esp_ip4addr_ntoa (&e->ip_info.ip, wifi_ip, sizeof (wifi_ip));
        wifi_connected = 1;
        console_printf ("\nwifi: connected to %s, IP %s - prompt :1968, teletype :23\n",
                        wifi_ssid, wifi_ip);
#if 0  /* TEST: mdns off to see whether it kills the link */
        if (!mdns_up && mdns_init () == ESP_OK) {         /* name: imp-esp.local */
            mdns_hostname_set ("imp-esp");
            mdns_up = 1;
            }
#endif
        }
    }
}

/* ---------------- manager task ---------------- */

static void wifi_mgr_task (void *arg)
{
(void) arg;
for (;;) {
    uint32_t bits = ulTaskNotifyTake (pdTRUE, portMAX_DELAY);

    if (bits & EV_RETRY)
        vTaskDelay (RETRY_MS / portTICK_PERIOD_MS);
    esp_wifi_connect ();
    }
}

/* ---------------- start (once) ---------------- */

/* The TCP/IP stack always comes up, credentials or not: the TCP console
   servers (:1968, :23) need lwIP, and a socket() before esp_netif_init()
   asserts in tcpip_send_msg_wait_sem (Invalid mbox). */
static void net_begin (void)
{
wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT ();

esp_netif_init ();
esp_event_loop_create_default ();
esp_netif_create_default_wifi_sta ();
esp_wifi_init (&ic);
esp_event_handler_instance_register (WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_evt,
                                     NULL, NULL);
esp_event_handler_instance_register (IP_EVENT, ESP_EVENT_ANY_ID, wifi_evt,
                                     NULL, NULL);
xTaskCreatePinnedToCore (wifi_mgr_task, "wifi_mgr", 3072, NULL, 5, &wifi_mgr, 0);
esp_wifi_set_mode (WIFI_MODE_STA);
}

/* ---------------- interface ---------------- */

void platform_wifi_init (void)
{
esp_err_t er = nvs_flash_init ();

if ((er == ESP_ERR_NVS_NO_FREE_PAGES) || (er == ESP_ERR_NVS_NEW_VERSION_FOUND)) {
    nvs_flash_erase ();
    nvs_flash_init ();
    }
creds_load ();
net_begin ();
if (wifi_ssid[0] != 0) {
    creds_apply ();
    esp_wifi_start ();
    wifi_started = 1;
    }
else
    console_printf ("wifi: no credentials - set them with: WIFI <ssid> <pass>\n");
}

int platform_wifi_set_creds (const char *ssid, const char *pass)
{
nvs_handle h;

if ((ssid == NULL) || (pass == NULL) || !*ssid)
    return -1;
if ((strlen (ssid) > 32) || (strlen (pass) > 63))
    return -1;
strcpy (wifi_ssid, ssid);
strcpy (wifi_pass, pass);

if (nvs_open ("wifi", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_str (h, "ssid", wifi_ssid);
    nvs_set_str (h, "pass", wifi_pass);
    nvs_commit (h);
    nvs_close (h);
    }
if (!wifi_started) {
    creds_apply ();
    esp_wifi_start ();
    wifi_started = 1;
    return 0;
    }
creds_apply ();
esp_wifi_disconnect ();
xTaskNotify (wifi_mgr, EV_CONNECT, eSetBits);
return 0;
}

int platform_wifi_connected (void)
{
return wifi_connected;
}

const char *platform_wifi_ssid (void)
{
return wifi_ssid;
}

const char *platform_wifi_ip (void)
{
return wifi_ip;
}

int platform_wifi_rssi (void)
{
wifi_ap_record_t rec;

if (esp_wifi_sta_get_ap_info (&rec) != ESP_OK)
    return 0;
return rec.rssi;
}
