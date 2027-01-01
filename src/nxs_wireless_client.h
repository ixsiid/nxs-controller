#pragma once
#include <stdint.h>
#include <stdbool.h>

enum nxs_result {
    NXS_OK = 0,

    NXS_ERR_AUTH,
    NXS_ERR_GATT_WRITE,
    NXS_ERR_DISCOVER,
    NXS_ERR_CONNECT,
    NXS_ERR_BLE_CREATION,

    NXS_ERR_UNDEFINED_ACTION,
    NXS_ERR_UNKNOWN,

    NXS_WRITE_OK,
    NXS_WRITE_NOT_SENT,    // 送信していない
    NXS_WRITE_UNCONFIRMED, // 送信したが、送信結果不明
};

void nxs_client_init(const char *peer_address_str, const uint8_t pin[4]);

enum nxs_result nxs_connect(void);
bool nxs_disconnect(void);
bool nxs_up(void);
bool nxs_down(void);

enum nxs_result nxs_connect_up_disconnect(int32_t timeout_ms);
enum nxs_result nxs_connect_down_disconnect(int32_t timeout_ms);