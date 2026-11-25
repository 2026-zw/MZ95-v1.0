#pragma once

#include "dual_network_board.h"
#include <wifi_station.h>

// Explicitly reject cellular mode before obtaining its network/client.
inline NetworkInterface* GetDeviceMcpWifiNetwork() {
    auto& board = static_cast<DualNetworkBoard&>(Board::GetInstance());
    if (board.GetNetworkType() != NetworkType::WIFI ||
        !WifiStation::GetInstance().IsConnected()) return nullptr;
    return board.GetNetwork();
}
