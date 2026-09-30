#ifndef BLE_VPG_RECEIVER_H
#define BLE_VPG_RECEIVER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

#define BLE_RESP_OK     "0101"
#define BLE_RESP_FAIL   "0100"
#define BLE_RATIO_240   "0001"

typedef void (*ble_vpg_url_cb_t)(const char *url);
typedef void (*ble_vpg_status_cb_t)(bool connected, bool advertising);

void ble_vpg_receiver_init(ble_vpg_url_cb_t cb);
void ble_vpg_receiver_set_status_cb(ble_vpg_status_cb_t cb);
void ble_vpg_receiver_deinit(void);
bool ble_vpg_receiver_notify(const char *str);
bool ble_vpg_receiver_is_ready(void);

#ifdef __cplusplus
}
#endif

#endif
