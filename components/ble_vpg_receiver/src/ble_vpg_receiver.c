#include "ble_vpg_receiver.h"

#include <string.h>
#include <stdio.h>

#include "esp_log.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "ble_vpg";

#define DEVICE_NAME             "DOIT_PSD"
#ifndef CONFIG_VPG_SERVER_URL_P1
#define CONFIG_VPG_SERVER_URL_P1 "http://tui.doit.am/sucai/uploads/"
#endif
#ifndef CONFIG_VPG_SERVER_URL_P2
#define CONFIG_VPG_SERVER_URL_P2 "http://tui.doit.am/second_dimension/uploads/20"
#endif
#define BLE_MAX_URL_LEN         512
#define BLE_RX_QUEUE_DEPTH      4
#define BLE_HOST_TASK_STACK     4096
#define BLE_HOST_TASK_PRIO      5
#define BLE_WORKER_TASK_STACK  4096
#define BLE_WORKER_TASK_PRIO   5

#define MFR_ID                  0xE5, 0x02
#define MFR_RES_240x240         0x01

static const ble_uuid128_t NUS_SVC_UUID = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e
);

static const ble_uuid128_t NUS_RX_UUID = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e
);

static const ble_uuid128_t NUS_TX_UUID = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e
);

static ble_vpg_url_cb_t s_url_cb;
static ble_vpg_status_cb_t s_status_cb;
static bool s_initialized;
static bool s_synced;
static uint8_t s_own_addr_type;
static uint16_t s_conn_handle;
static bool s_subscribed;
static uint16_t s_tx_val_handle;
static int s_platform; /* 1 for 0201, 2 for 0202 */

typedef struct {
    char buf[BLE_MAX_URL_LEN];
    uint16_t len;
} rx_msg_t;

static QueueHandle_t s_rx_queue;
static TaskHandle_t s_worker_task;

static int gap_event_handler(struct ble_gap_event *event, void *arg);

static void report_status(bool connected, bool advertising)
{
    if (s_status_cb) {
        s_status_cb(connected, advertising);
    }
}

void ble_vpg_receiver_set_status_cb(ble_vpg_status_cb_t cb)
{
    s_status_cb = cb;
}

static int gatt_chr_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg);

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &NUS_SVC_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &NUS_RX_UUID.u,
                .access_cb = gatt_chr_access,
                .flags = BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &NUS_TX_UUID.u,
                .access_cb = gatt_chr_access,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_tx_val_handle,
            },
            { 0 },
        },
    },
    { 0 },
};

static int gatt_chr_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ble_uuid_cmp(&NUS_RX_UUID.u, ctxt->chr->uuid) == 0) {
        uint16_t om_len = OS_MBUF_PKTLEN(ctxt->om);
        if (om_len == 0) {
            return 0;
        }

        rx_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        uint16_t copy_len = om_len < (BLE_MAX_URL_LEN - 1) ? om_len : (BLE_MAX_URL_LEN - 1);
        int rc = ble_hs_mbuf_to_flat(ctxt->om, msg.buf, copy_len, &msg.len);
        if (rc != 0) {
            ESP_LOGE(TAG, "mbuf_to_flat failed: %d", rc);
            return rc;
        }
        msg.buf[msg.len] = '\0';

        if (s_rx_queue && xQueueSend(s_rx_queue, &msg, 0) != pdTRUE) {
            ESP_LOGW(TAG, "RX queue full, dropping data");
        }
        return 0;
    }

    if (ble_uuid_cmp(&NUS_TX_UUID.u, ctxt->chr->uuid) == 0) {
        return 0;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static void send_response(const char *str)
{
    if (!s_initialized || !s_subscribed || !str) return;

    size_t len = strlen(str);
    struct os_mbuf *om = ble_hs_mbuf_from_flat((const uint8_t *)str, len);
    if (!om) {
        ESP_LOGE(TAG, "mbuf_from_flat failed");
        return;
    }

    os_mbuf_append(om, "\n", 1);

    int rc = ble_gatts_notify_custom(s_conn_handle, s_tx_val_handle, om);
    if (rc != 0) {
        ESP_LOGE(TAG, "notify failed: %d", rc);
    }
}

static void worker_task_fn(void *arg)
{
    rx_msg_t msg;
    for (;;) {
        if (xQueueReceive(s_rx_queue, &msg, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        ESP_LOGI(TAG, "received: %s", msg.buf);

        if (strcmp(msg.buf, "0201") == 0 || strcmp(msg.buf, "0202") == 0) {
            if (!s_subscribed) {
                ESP_LOGW(TAG, "platform select ignored: not subscribed");
                continue;
            }
            send_response(msg.buf);
            vTaskDelay(pdMS_TO_TICKS(100));
            send_response(BLE_RATIO_240);
            s_platform = (strcmp(msg.buf, "0202") == 0) ? 2 : 1;
            ESP_LOGI(TAG, "platform set to %d", s_platform);
            continue;
        }

        if (s_url_cb) {
            char url[BLE_MAX_URL_LEN];
            const char *prefix = (s_platform == 2) ? CONFIG_VPG_SERVER_URL_P2 : CONFIG_VPG_SERVER_URL_P1;
            if (strstr(msg.buf, "http://") == msg.buf ||
                strstr(msg.buf, "https://") == msg.buf) {
                snprintf(url, sizeof(url), "%s", msg.buf);
            } else {
                snprintf(url, sizeof(url), "%s%s", prefix, msg.buf);
            }
            s_url_cb(url);
        }
    }
}

static void start_advertising(void)
{
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;
    struct ble_hs_adv_fields sr_fields;
    int rc;

    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

    uint8_t mfr_data[7] = { MFR_ID, 0x00, 0x00, MFR_RES_240x240, 0x00, 0x01 };
    uint8_t addr_val[6];
    rc = ble_hs_id_copy_addr(s_own_addr_type, addr_val, NULL);
    if (rc == 0) {
        mfr_data[2] = addr_val[4];
        mfr_data[3] = addr_val[5];
    }
    fields.mfg_data = mfr_data;
    fields.mfg_data_len = sizeof(mfr_data);

    fields.name = (uint8_t *)DEVICE_NAME;
    fields.name_len = strlen(DEVICE_NAME);
    fields.name_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv set fields failed: %d", rc);
        return;
    }

    memset(&sr_fields, 0, sizeof(sr_fields));
    sr_fields.uuids128 = &NUS_SVC_UUID;
    sr_fields.num_uuids128 = 1;
    sr_fields.uuids128_is_complete = 1;

    rc = ble_gap_adv_rsp_set_fields(&sr_fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "scan response set fields failed: %d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    adv_params.itvl_min = BLE_GAP_ADV_ITVL_MS(100);
    adv_params.itvl_max = BLE_GAP_ADV_ITVL_MS(110);

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, gap_event_handler, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv start failed: %d", rc);
        return;
    }

    ESP_LOGI(TAG, "advertising started");
}

static void update_conn_params(uint16_t conn_handle)
{
    struct ble_gap_conn_desc desc;
    int rc = ble_gap_conn_find(conn_handle, &desc);
    if (rc != 0) return;

    struct ble_gap_upd_params params = {
        .itvl_min = desc.conn_itvl,
        .itvl_max = desc.conn_itvl,
        .latency = 3,
        .supervision_timeout = desc.supervision_timeout,
    };
    ble_gap_update_params(conn_handle, &params);
}

static int gap_event_handler(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        ESP_LOGI(TAG, "connect %s; status=%d",
                 event->connect.status == 0 ? "ok" : "fail",
                 event->connect.status);
        if (event->connect.status != 0) {
            report_status(false, true);
            start_advertising();
        } else {
            s_conn_handle = event->connect.conn_handle;
            s_subscribed = false;
            report_status(true, false);
            update_conn_params(s_conn_handle);
        }
        break;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnect; reason=%d", event->disconnect.reason);
        s_conn_handle = 0;
        s_subscribed = false;
        report_status(false, true);
        start_advertising();
        break;

    case BLE_GAP_EVENT_SUBSCRIBE:
        ESP_LOGI(TAG, "subscribe; attr_handle=%d cur=%d",
                 event->subscribe.attr_handle,
                 event->subscribe.cur_notify);
        if (event->subscribe.attr_handle == s_tx_val_handle) {
            s_subscribed = event->subscribe.cur_notify;
            if (s_subscribed) {
                s_conn_handle = event->subscribe.conn_handle;
                vTaskDelay(pdMS_TO_TICKS(200));
                send_response(BLE_RATIO_240);
            }
        }
        break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ESP_LOGI(TAG, "adv complete");
        start_advertising();
        break;

    case BLE_GAP_EVENT_CONN_UPDATE:
        break;

    default:
        break;
    }
    return 0;
}

static void ble_on_sync(void)
{
    s_synced = true;
    int rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "infer addr failed: %d", rc);
        return;
    }

    uint8_t addr_val[6];
    rc = ble_hs_id_copy_addr(s_own_addr_type, addr_val, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "copy addr failed: %d", rc);
        return;
    }
    ESP_LOGI(TAG, "device addr: %02x:%02x:%02x:%02x:%02x:%02x",
             addr_val[5], addr_val[4], addr_val[3],
             addr_val[2], addr_val[1], addr_val[0]);

    start_advertising();
    report_status(false, true);
}

static void ble_on_reset(int reason)
{
    ESP_LOGE(TAG, "ble reset; reason=%d", reason);
    s_synced = false;
}

static void ble_host_task_fn(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_vpg_receiver_init(ble_vpg_url_cb_t cb)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "already initialized");
        return;
    }

    s_url_cb = cb;
    s_conn_handle = 0;
    s_subscribed = false;
    s_synced = false;
    s_own_addr_type = 0;

    s_rx_queue = xQueueCreate(BLE_RX_QUEUE_DEPTH, sizeof(rx_msg_t));
    if (!s_rx_queue) {
        ESP_LOGE(TAG, "failed to create RX queue");
        return;
    }

    xTaskCreate(worker_task_fn, "ble_vpg_wk",
                BLE_WORKER_TASK_STACK, NULL,
                BLE_WORKER_TASK_PRIO, &s_worker_task);

    ESP_ERROR_CHECK(nimble_port_init());

    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts count cfg failed: %d", rc);
        return;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts add svcs failed: %d", rc);
        return;
    }

    rc = ble_svc_gap_device_name_set(DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGE(TAG, "set device name failed: %d", rc);
        return;
    }

    nimble_port_freertos_init(ble_host_task_fn);

    s_initialized = true;
    ESP_LOGI(TAG, "initialized");
}

void ble_vpg_receiver_deinit(void)
{
    if (!s_initialized) {
        return;
    }

    if (s_conn_handle) {
        ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    }

    report_status(false, false);

    nimble_port_stop();
    nimble_port_deinit();

    vTaskDelete(s_worker_task);
    s_worker_task = NULL;

    if (s_rx_queue) {
        vQueueDelete(s_rx_queue);
        s_rx_queue = NULL;
    }

    s_initialized = false;
    s_synced = false;
    s_url_cb = NULL;
    ESP_LOGI(TAG, "deinitialized");
}

bool ble_vpg_receiver_notify(const char *str)
{
    if (!s_initialized) {
        ESP_LOGE(TAG, "notify failed: not initialized");
        return false;
    }
    if (!s_subscribed) {
        ESP_LOGE(TAG, "notify failed: not subscribed");
        return false;
    }
    if (!str) {
        ESP_LOGE(TAG, "notify failed: null string");
        return false;
    }
    ESP_LOGI(TAG, "notify: %s", str);

    size_t len = strlen(str);
    struct os_mbuf *om = ble_hs_mbuf_from_flat((const uint8_t *)str, len);
    if (!om) {
        ESP_LOGE(TAG, "mbuf_from_flat failed");
        return false;
    }

    os_mbuf_append(om, "\n", 1);

    int rc = ble_gatts_notify_custom(s_conn_handle, s_tx_val_handle, om);
    if (rc != 0) {
        ESP_LOGE(TAG, "notify failed: %d", rc);
        return false;
    }

    return true;
}

bool ble_vpg_receiver_is_ready(void)
{
    return s_initialized && s_synced;
}
