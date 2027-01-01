#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/bluetooth/addr.h>
#include <string.h>
#include "nxs_wireless_client.h"

/*
 * NXS Wireless
 *   Service:               a5c1c000-cc20-ba91-0c1a-ef3f9e643d79
 *   Characteristic(auth):  a5c1cc02-cc20-ba91-0c1a-ef3f9e643d79
 *   Characteristic(ctrl):  a5c1cc01-cc20-ba91-0c1a-ef3f9e643d79
 *
 * ESP32-S3実装からの移植: 接続先(BlakBullet)に直接つなぎ、
 * 認証用キャラクタリスティックにPINを書き込んでから、
 * 制御用キャラクタリスティックにシフトコマンドを書き込む。
 * シフトコマンドの末尾6バイトは「接続先自身のMACアドレス」。
 */

#define BT_UUID_NXS_AUTH_VAL BT_UUID_128_ENCODE(0xa5c1cc02, 0xcc20, 0xba91, 0x0c1a, 0xef3f9e643d79)
#define BT_UUID_NXS_CTRL_VAL BT_UUID_128_ENCODE(0xa5c1cc01, 0xcc20, 0xba91, 0x0c1a, 0xef3f9e643d79)

static const struct bt_uuid_128 nxs_auth_uuid = BT_UUID_INIT_128(BT_UUID_NXS_AUTH_VAL);
static const struct bt_uuid_128 nxs_ctrl_uuid = BT_UUID_INIT_128(BT_UUID_NXS_CTRL_VAL);

static bt_addr_le_t peer_addr;
static uint8_t nxs_pin[4];
static uint8_t command_shift_up[8]   = {0x10, 0x00, 0, 0, 0, 0, 0, 0};
static uint8_t command_shift_down[8] = {0x11, 0x00, 0, 0, 0, 0, 0, 0};

static struct bt_conn* conn;
static uint16_t auth_handle, ctrl_handle;

static struct bt_gatt_discover_params disc_params;
static struct bt_gatt_write_params write_params;

static K_SEM_DEFINE(sem_connected, 0, 1);
static K_SEM_DEFINE(sem_disconnected, 0, 1);
static K_SEM_DEFINE(sem_discovered, 0, 1);
static K_SEM_DEFINE(sem_written, 0, 1);
static K_SEM_DEFINE(sem_conn_free, 1, 1);
static bool last_op_ok;

#define NXS_ATTEMPTS 3
#define NXS_RETRY_DELAY_MS 65

static k_timepoint_t deadline;
static k_timeout_t wait_for(int max_ms) {
    k_timeout_t left = sys_timepoint_timeout(deadline);
    k_timeout_t cap = K_MSEC(max_ms);
    if (K_TIMEOUT_EQ(left, K_FOREVER)) return cap;
    return left.ticks < cap.ticks ? left : cap;
}

enum {
    DISC_AUTH,
	DISC_CTRL 
};

static int disc_target;

static const struct bt_le_conn_param fast_conn_param = {
    .interval_min = 6, /* 7.5ms (単位は1.25ms) */
    .interval_max = 6,
    .latency	   = 0,
    .timeout	   = 400, /* 4秒 */
};

static uint8_t discover_cb(struct bt_conn* c, const struct bt_gatt_attr* attr,
					  struct bt_gatt_discover_params* params) {
	if (attr) {
		struct bt_gatt_chrc* chrc = attr->user_data;
		if (disc_target == DISC_AUTH) {
			auth_handle = chrc->value_handle;
		} else {
			ctrl_handle = chrc->value_handle;
		}
		printk("discover_cb: found handle=0x%04x\n", chrc->value_handle);
		last_op_ok = true;
		k_sem_give(&sem_discovered); /* ← 抜けていた。これがないとタイムアウトまで5秒待たされる */
		return BT_GATT_ITER_STOP;
	}
	printk("discover_cb: not found (target=%d)\n", disc_target);
	k_sem_give(&sem_discovered);
	return BT_GATT_ITER_STOP;
}

static bool discover_characteristic(const struct bt_uuid* uuid, int target) {
	disc_target = target;
	last_op_ok  = false;
	k_sem_reset(&sem_discovered);

	disc_params.uuid		= uuid;
	disc_params.func		= discover_cb;
	disc_params.start_handle = 0x0001;
	disc_params.end_handle	= 0xffff;
	disc_params.type		= BT_GATT_DISCOVER_CHARACTERISTIC;

	int err;
    err = bt_gatt_discover(conn, &disc_params);
	if (err) {
		printk("bt_gatt_discover: err=%d\n", err);
		return false;
	}

    err = k_sem_take(&sem_discovered, wait_for(5000));
	if (err) {
		printk("discover timed out: err=%d\n", err);
	}
	return last_op_ok;
}

static void write_cb(struct bt_conn* c, uint8_t err, struct bt_gatt_write_params* params) {
	printk("write_cb: att_err=0x%02x handle=0x%04x\n", err, params->handle);
	last_op_ok = (err == 0);
	k_sem_give(&sem_written);
}

static enum nxs_result gatt_write(uint16_t handle, const uint8_t* data, size_t len, k_timeout_t timeout) {
	if (!handle) return NXS_WRITE_NOT_SENT;

	last_op_ok = false;
	k_sem_reset(&sem_written);

	write_params.func	= write_cb;
	write_params.handle = handle;
	write_params.offset = 0;
	write_params.data	= data;
	write_params.length = len;

	int err;
    err = bt_gatt_write(conn, &write_params);
	if (err) {
		printk("bt_gatt_write: err=%d\n", err);
		return NXS_WRITE_NOT_SENT;
	}

    err = k_sem_take(&sem_written, timeout);
	if (err) {
		printk("write timed out: err=%d\n", err);
		return NXS_WRITE_UNCONFIRMED;
	}
	return last_op_ok ? NXS_WRITE_OK : NXS_WRITE_UNCONFIRMED;
}

static void connected_cb(struct bt_conn* c, uint8_t err) {
	printk("connected_cb: err=0x%02x\n", err);
	last_op_ok = (err == 0);
	k_sem_give(&sem_connected);
}

static void disconnected_cb(struct bt_conn* c, uint8_t reason) {
	printk("disconnected_cb: reason=0x%02x\n", reason);
	k_sem_give(&sem_disconnected);
}

static void recycled_cb() { k_sem_give(&sem_conn_free); }

BT_CONN_CB_DEFINE(nxs_conn_cbs) = {
    .connected    = connected_cb,
    .disconnected = disconnected_cb,
    .recycled     = recycled_cb,
};

void nxs_client_init(const char* peer_address_str, const uint8_t pin[4]) {
	bt_addr_le_from_str(peer_address_str, "random", &peer_addr);

	memcpy(&command_shift_up[2], peer_addr.a.val, 6);
	memcpy(&command_shift_down[2], peer_addr.a.val, 6);
	memcpy(nxs_pin, pin, 4);
}

enum nxs_result nxs_connect(void) {
	auth_handle = 0;
	ctrl_handle = 0;

	if (conn) nxs_disconnect();

    if (k_sem_take(&sem_conn_free, wait_for(2000))) printk("conn object not recycled yet\n");

	k_sem_reset(&sem_connected);
	last_op_ok = false;

	int err;
    err = bt_conn_le_create(&peer_addr, BT_CONN_LE_CREATE_CONN, &fast_conn_param, &conn);
	if (err) {
		printk("bt_conn_le_create: err=%d\n", err);
		conn = NULL;
        k_sem_give(&sem_conn_free);
		return NXS_ERR_BLE_CREATION;
	}

    err = k_sem_take(&sem_connected, wait_for(5000));
	if (err) {
		printk("connect timed out, cancel: err=%d\n", err);
		bt_conn_disconnect(conn, BT_HCI_ERR_LOCALHOST_TERM_CONN);
        k_sem_take(&sem_connected, K_SECONDS(1));
		last_op_ok = false;
	}

	if (!last_op_ok) {
		printk("connect failed\n");
		/* 失敗でも、bt_conn_le_create で得た参照は必ず解放する */
		bt_conn_unref(conn);
		conn = NULL;
		return NXS_ERR_CONNECT;
	}

	if (!discover_characteristic(&nxs_auth_uuid.uuid, DISC_AUTH)) {
		printk("auth characteristic discover failed\n");
        nxs_disconnect();
        return NXS_ERR_AUTH;
	}
	if (gatt_write(auth_handle, nxs_pin, sizeof(nxs_pin), wait_for(5000)) != NXS_WRITE_OK) {
		printk("pin write failed\n");
        nxs_disconnect();
		return NXS_ERR_GATT_WRITE;
	}
	if (!discover_characteristic(&nxs_ctrl_uuid.uuid, DISC_CTRL)) {
		printk("control characteristic discover failed\n");
        nxs_disconnect();
		return NXS_ERR_DISCOVER;
	}

	return NXS_OK;
}

bool nxs_disconnect(void) {
	if (!conn) return true;

	k_sem_reset(&sem_disconnected);

	int err;
    err = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	if (err) {
		printk("bt_conn_disconnect: err=%d\n", err);
	} else {
        err = k_sem_take(&sem_disconnected, K_SECONDS(1));
		if (err) {
			printk("disconnect timed out: err = %d\n", err);
		}
    }

	bt_conn_unref(conn);
	conn = NULL;
	return true;
}

bool nxs_up(void) { return gatt_write(ctrl_handle, command_shift_up, sizeof(command_shift_up), K_SECONDS(2)) == NXS_WRITE_OK; }
bool nxs_down(void) { return gatt_write(ctrl_handle, command_shift_down, sizeof(command_shift_down), K_SECONDS(2)) == NXS_WRITE_OK; }

static enum nxs_result shift_with_retry(const uint8_t* command, size_t len, int32_t timeout_ms) {
    enum nxs_result result = NXS_ERR_UNKNOWN;
	deadline = sys_timepoint_calc(K_MSEC(timeout_ms));

	for (int attempt = 1; attempt <= NXS_ATTEMPTS; attempt++) {
		if (attempt > 1) k_msleep(NXS_RETRY_DELAY_MS);
		if (sys_timepoint_expired(deadline)) break;
		printk("attempt %d/%d\n", attempt, NXS_ATTEMPTS);

        result = nxs_connect();
		if (result != NXS_OK) continue;

		/* 締め切り後は送らない。忘れた頃に変速するのを防ぐ */
		if (sys_timepoint_expired(deadline)) {
			nxs_disconnect();
			break;
		}

		/* 送信後の応答待ちは締め切りで打ち切らない */
		result = gatt_write(ctrl_handle, command, len, K_SECONDS(2));
		nxs_disconnect();

		if (result != NXS_WRITE_NOT_SENT) break;
	}

	return result;
}

enum nxs_result nxs_connect_up_disconnect(int32_t timeout_ms) {
    return shift_with_retry(command_shift_up, sizeof(command_shift_up), timeout_ms);
}

enum nxs_result nxs_connect_down_disconnect(int32_t timeout_ms) {
    return shift_with_retry(command_shift_down, sizeof(command_shift_down), timeout_ms);
}
