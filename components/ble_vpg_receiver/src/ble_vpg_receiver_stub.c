// BLE 关闭时的空实现：保证上层调用（VPG 页面）仍可链接
#include "ble_vpg_receiver.h"

void ble_vpg_receiver_init(ble_vpg_url_cb_t cb)
{
    (void)cb;
}

void ble_vpg_receiver_set_status_cb(ble_vpg_status_cb_t cb)
{
    (void)cb;
}

void ble_vpg_receiver_deinit(void)
{
}

bool ble_vpg_receiver_notify(const char *str)
{
    (void)str;
    return false;
}

bool ble_vpg_receiver_is_ready(void)
{
    return false;
}
