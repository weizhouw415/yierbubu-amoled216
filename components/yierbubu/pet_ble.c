// Nordic UART Service for the owner's local Mac bridge. BLE callbacks only
// queue short commands; LVGL and the pet state are touched by the GUI task.
#include "pet_ble.h"
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define LINE_SIZE 64
typedef struct { char text[LINE_SIZE]; } line_item;
static QueueHandle_t line_queue;
static uint16_t tx_handle;
static _Atomic uint16_t connection = BLE_HS_CONN_HANDLE_NONE;
static uint8_t own_addr_type;
static bool started;
static bool start_attempted;
static bool synced;
static struct ble_npl_callout adv_watchdog;
static char incoming[LINE_SIZE];
static size_t incoming_len;
static bool discard_line;
void ble_store_config_init(void);

static const ble_uuid128_t service_uuid = BLE_UUID128_INIT(
    0x9e,0xca,0xdc,0x24,0x0e,0xe5,0xa9,0xe0,0x93,0xf3,0xa3,0xb5,0x01,0x00,0x40,0x6e);
static const ble_uuid128_t rx_uuid = BLE_UUID128_INIT(
    0x9e,0xca,0xdc,0x24,0x0e,0xe5,0xa9,0xe0,0x93,0xf3,0xa3,0xb5,0x02,0x00,0x40,0x6e);
static const ble_uuid128_t tx_uuid = BLE_UUID128_INIT(
    0x9e,0xca,0xdc,0x24,0x0e,0xe5,0xa9,0xe0,0x93,0xf3,0xa3,0xb5,0x03,0x00,0x40,0x6e);

static int on_access(uint16_t conn_handle, uint16_t attr_handle,
                     struct ble_gatt_access_ctxt *context, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t bytes[128];
    uint16_t count = 0;
    if (OS_MBUF_PKTLEN(context->om) > sizeof(bytes) ||
        ble_hs_mbuf_to_flat(context->om, bytes, sizeof(bytes), &count) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    for (uint16_t i = 0; i < count; ++i) {
        if (bytes[i] == '\n' || bytes[i] == '\r') {
            if (!discard_line && incoming_len) {
                line_item item = {0};
                memcpy(item.text, incoming, incoming_len);
                xQueueSend(line_queue, &item, 0);
            }
            incoming_len = 0;
            discard_line = false;
        } else if (!discard_line && incoming_len < LINE_SIZE - 1) {
            incoming[incoming_len++] = (char)bytes[i];
        } else {
            discard_line = true;
        }
    }
    return 0;
}

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = &rx_uuid.u, .access_cb = on_access,
              .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC },
            { .uuid = &tx_uuid.u, .access_cb = on_access,
              .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &tx_handle },
            {0}
        },
    },
    {0}
};

static void advertise(void);

static void schedule_adv_watchdog(void)
{
    ble_npl_time_t ticks = 0;
    if (ble_npl_time_ms_to_ticks(3000, &ticks) == BLE_NPL_OK) {
        ble_npl_callout_reset(&adv_watchdog, ticks);
    }
}

static void adv_watchdog_cb(struct ble_npl_event *ev)
{
    (void)ev;
    if (synced && connection == BLE_HS_CONN_HANDLE_NONE && !ble_gap_adv_active()) {
        ESP_LOGW("YierBLE", "Advertising inactive while disconnected; restarting");
        advertise();
    }
    schedule_adv_watchdog();
}

static int on_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            connection = event->connect.conn_handle;
            incoming_len = 0;
            discard_line = false;
            struct ble_gap_upd_params upd = {
                .itvl_min = 12,             // 15 ms
                .itvl_max = 24,             // 30 ms
                .latency = 4,
                .supervision_timeout = 400, // 4.0 s
            };
            ble_gap_update_params(event->connect.conn_handle, &upd);
            ESP_LOGI("YierBLE", "Connected handle=%u", (unsigned)event->connect.conn_handle);
        } else {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI("YierBLE", "Disconnected handle=%u reason=%d",
                 (unsigned)event->disconnect.conn.conn_handle, event->disconnect.reason);
        if (connection == event->disconnect.conn.conn_handle) {
            connection = BLE_HS_CONN_HANDLE_NONE;
            incoming_len = 0;
            discard_line = false;
        }
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI("YierBLE", "Encryption status: %d", event->enc_change.status);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        ESP_LOGI("YierBLE", "Repeat pairing requested; replaced old bond");
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    default: break;
    }
    return 0;
}

static void advertise(void)
{
    if (!synced || connection != BLE_HS_CONN_HANDLE_NONE || ble_gap_adv_active()) return;
    struct ble_hs_adv_fields fields = {0};
    const char *name = ble_svc_gap_device_name();
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (const uint8_t *)name;
    fields.name_len = strlen(name);
    fields.name_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGW("YierBLE", "adv_set_fields failed: %d", rc);
        return;
    }
    struct ble_hs_adv_fields rsp = {0};
    rsp.uuids128 = &service_uuid;
    rsp.num_uuids128 = 1;
    rsp.uuids128_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (rc != 0) {
        ESP_LOGW("YierBLE", "adv_rsp_set_fields failed: %d", rc);
    }
    struct ble_gap_adv_params params = {0};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    params.itvl_min = 48;  // 30 ms
    params.itvl_max = 160; // 100 ms
    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, on_gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE("YierBLE", "Advertising failed: %d", rc);
    }
}

static void on_reset(int reason)
{
    synced = false;
    connection = BLE_HS_CONN_HANDLE_NONE;
    incoming_len = 0;
    discard_line = false;
    ESP_LOGW("YierBLE", "NimBLE host reset: reason=%d", reason);
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &own_addr_type) != 0) {
        ESP_LOGE("YierBLE", "Unable to configure BLE address");
        return;
    }
    synced = true;
    advertise();
    schedule_adv_watchdog();
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool pet_ble_start(void)
{
    if (started) return true;
    if (start_attempted) return false;
    start_attempted = true;
    esp_err_t nvs_rc = nvs_flash_init();
    if (nvs_rc == ESP_ERR_NVS_NO_FREE_PAGES || nvs_rc == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW("YierBLE", "Recovering NVS flash (%d)", (int)nvs_rc);
        if (nvs_flash_erase() != ESP_OK) return false;
        nvs_rc = nvs_flash_init();
    }
    if (nvs_rc != ESP_OK) return false;
    line_queue = xQueueCreate(32, sizeof(line_item));
    if (!line_queue) return false;
    if (nimble_port_init() != ESP_OK) return false;
    ble_npl_callout_init(&adv_watchdog, nimble_port_get_dflt_eventq(), adv_watchdog_cb, NULL);
    // Pair before accepting commands: the Mac may send physical key events.
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) != 0 || ble_gatts_add_svcs(services) != 0) return false;
    uint8_t mac[6];
    char name[24] = "YierBubu";
    if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK)
        snprintf(name, sizeof(name), "YierBubu-%02X%02X", mac[4], mac[5]);
    if (ble_svc_gap_device_name_set(name) != 0) return false;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    started = true;
    ESP_LOGI("YierBLE", "Starting %s", name);
    return true;
}

bool pet_ble_receive(char *line, size_t capacity)
{
    line_item item;
    if (!line || capacity == 0 || !line_queue || xQueueReceive(line_queue, &item, 0) != pdTRUE) return false;
    snprintf(line, capacity, "%s", item.text);
    return true;
}

bool pet_ble_connected(void) { return connection != BLE_HS_CONN_HANDLE_NONE; }

void pet_ble_notify(const char *line)
{
    if (connection == BLE_HS_CONN_HANDLE_NONE || !tx_handle || !line) return;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(line, strlen(line));
    if (om) ble_gatts_notify_custom(connection, tx_handle, om);
}
