/*
 * korz-caliper: finds, connects, pairs and remembers the Bluetooth device (caliper).
 *
 * One radio scanner, two users: ZMK's split central scans for the halves, this module scans for
 * the caliper. ZMK's calls to bt_le_scan_start/stop are wrapped (see CMakeLists.txt) so that one
 * scan serves both, every advertisement goes to ZMK first, and a stop is real when either side
 * needs to open a connection (the radio cannot scan and connect at the same time).
 */
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gap.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/logging/log.h>
#include <string.h>

#include "caliper_internal.h"
#include "caliper_config_load.h"

LOG_MODULE_REGISTER(korz_caliper, CONFIG_KORZ_CALIPER_LOG_LEVEL);

#define MS_TO_SCAN_UNITS(ms) ((ms) * 8 / 5) /* 0.625 ms units */

/* ---------------------------------------------------------------------------------------------
 * State
 * ------------------------------------------------------------------------------------------- */

static K_MUTEX_DEFINE(lock);

static bool enabled = true;
static bool started;            /* CAL_START_DELAY_MS has passed */
static struct bt_conn *cal_conn; /* our link (also while it is being created) */
static bool connecting;          /* bt_conn_le_create sent, waiting for the result */
static bool ready;               /* reports are coming */
static bool hunting;             /* a hunt is on: harder scan, even with the window closed */
static bool scanning_hunt;       /* ... with the hunt parameters */
static bool window_open = (CAL_SEARCH_MINUTES == 0); /* a search window is open (always, with 0) */

static bool have_bond;
static bt_addr_le_t bond_addr;

/* scanner sharing */
static bt_le_scan_cb_t *zmk_cb; /* non-NULL: ZMK's split central wants a scan */
static struct bt_le_scan_param zmk_param;
static bool scanning;      /* the real scanner is running */
static bool scanning_zmk;  /* ... with ZMK's parameters */
static bool scanning_us;   /* ... active, for the caliper */

/* Active: many devices send their name and HID service only in the scan response. */
static const struct bt_le_scan_param cal_param = {
	.type = BT_LE_SCAN_TYPE_ACTIVE,
	/* no duplicate filter: a device first seen too far away must be seen again when closer */
	.options = BT_LE_SCAN_OPT_NONE,
	.interval = MS_TO_SCAN_UNITS(CAL_SCAN_INTERVAL_MS),
	.window = MS_TO_SCAN_UNITS(CAL_SCAN_WINDOW_MS),
};

static void apply_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(apply_work, apply_fn);
static void window_end_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(window_work, window_end_fn);
static void hunt_end_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(hunt_work, hunt_end_fn);

ZMK_EVENT_IMPL(korz_caliper_changed);

/* tell displays and lights when what they show has changed (state or on/off) */
static void notify(void)
{
	static int last_state = -1;
	static int last_enabled = -1;
	enum korz_caliper_state st = korz_caliper_state();

	if ((int)st == last_state && (int)enabled == last_enabled) {
		return;
	}
	last_state = st;
	last_enabled = enabled;
	raise_korz_caliper_changed((struct korz_caliper_changed){.state = st, .enabled = enabled});
}

int __real_bt_le_scan_start(const struct bt_le_scan_param *param, bt_le_scan_cb_t cb);
int __real_bt_le_scan_stop(void);

/* ---------------------------------------------------------------------------------------------
 * Public state
 * ------------------------------------------------------------------------------------------- */

enum korz_caliper_state korz_caliper_state(void)
{
	if (!enabled) {
		return KORZ_CALIPER_OFF;
	}
	if (ready) {
		return KORZ_CALIPER_READY;
	}
	if (cal_conn != NULL && !connecting) {
		return KORZ_CALIPER_SETUP;
	}
	if (hunting) {
		return KORZ_CALIPER_HUNTING;
	}
	if (!window_open) {
		return KORZ_CALIPER_RESTING;
	}
	return KORZ_CALIPER_SEARCHING;
}

bool korz_caliper_is_paired(void) { return have_bond; }
bool korz_caliper_is_enabled(void) { return enabled; }

/* ---------------------------------------------------------------------------------------------
 * Scanner
 * ------------------------------------------------------------------------------------------- */

static bool we_want_scan(void)
{
	return enabled && started && cal_conn == NULL && (window_open || hunting);
}

static void scan_stop_locked(void)
{
	if (scanning) {
		int err = __real_bt_le_scan_stop();

		if (err && err != -EALREADY) {
			LOG_WRN("scan stop failed (%d)", err);
		}
		scanning = false;
	}
}

static void scan_cb(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
		    struct net_buf_simple *ad);

/* Start, change or stop the real scanner to match what ZMK and the caliper need. */
static int apply_locked(void)
{
	bool for_zmk = zmk_cb != NULL;
	bool for_us = we_want_scan();

	if (connecting) {
		return 0; /* radio busy opening our link; on_connected() comes back here */
	}
	if (!for_zmk && !for_us) {
		scan_stop_locked();
		return 0;
	}
	bool hunt = for_us && hunting;

	if (scanning && scanning_zmk == for_zmk && scanning_us == for_us && scanning_hunt == hunt) {
		return 0; /* already running with the right parameters */
	}

	scan_stop_locked();

	struct bt_le_scan_param p = for_zmk ? zmk_param : cal_param;

	if (for_us) {
		p.type = BT_LE_SCAN_TYPE_ACTIVE; /* ZMK ignores scan responses, so this is safe */
		p.options &= ~BT_LE_SCAN_OPT_FILTER_DUPLICATE;
	}
	if (hunt) {
		p.interval = MS_TO_SCAN_UNITS(CAL_HUNT_SCAN_INTERVAL_MS);
		p.window = MS_TO_SCAN_UNITS(CAL_HUNT_SCAN_WINDOW_MS);
	}
	int err = __real_bt_le_scan_start(&p, scan_cb);

	if (err && err != -EALREADY) {
		LOG_WRN("scan start failed (%d), retry in 1 s", err);
		k_work_reschedule(&apply_work, K_SECONDS(1));
		return 0; /* retried here; ZMK keeps believing it scans, which is what we want */
	}
	scanning = true;
	scanning_zmk = for_zmk;
	scanning_us = for_us;
	scanning_hunt = hunt;
	return 0;
}

static void apply_fn(struct k_work *work)
{
	k_mutex_lock(&lock, K_FOREVER);
	apply_locked();
	k_mutex_unlock(&lock);
	notify();
}

/* ZMK's split central calls these through the linker wrap. */
int __wrap_bt_le_scan_start(const struct bt_le_scan_param *param, bt_le_scan_cb_t cb)
{
	k_mutex_lock(&lock, K_FOREVER);
	zmk_cb = cb;
	zmk_param = *param;
	int err = apply_locked();
	k_mutex_unlock(&lock);
	return err;
}

int __wrap_bt_le_scan_stop(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	zmk_cb = NULL;
	scan_stop_locked(); /* real stop: ZMK is about to open a link to a half */
	/* Our scan comes back when that link is up (on_connected) or the attempt timed out. */
	k_work_reschedule(&apply_work, K_MSEC(3500));
	k_mutex_unlock(&lock);
	return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Recognising the caliper
 * ------------------------------------------------------------------------------------------- */

struct adv_info {
	bool hid;
	char name[32];
};

static bool adv_parse(struct bt_data *data, void *user_data)
{
	struct adv_info *info = user_data;

	switch (data->type) {
	case BT_DATA_UUID16_SOME:
	case BT_DATA_UUID16_ALL:
		for (int i = 0; i + 1 < data->data_len; i += 2) {
			if (sys_get_le16(&data->data[i]) == BT_UUID_HIDS_VAL) {
				info->hid = true;
			}
		}
		break;
	case BT_DATA_GAP_APPEARANCE:
		if (data->data_len == 2) {
			uint16_t app = sys_get_le16(data->data);

			/* category 0x03C0: Human Interface Device (keyboard, generic HID, ...) */
			if ((app >> 6) == (0x03C0 >> 6)) {
				info->hid = true;
			}
		}
		break;
	case BT_DATA_NAME_SHORTENED:
	case BT_DATA_NAME_COMPLETE: {
		size_t n = MIN(data->data_len, sizeof(info->name) - 1);

		memcpy(info->name, data->data, n);
		info->name[n] = '\0';
		break;
	}
	default:
		break;
	}
	return true;
}

static void cal_connect(const bt_addr_le_t *addr)
{
	char s[BT_ADDR_LE_STR_LEN];

	k_mutex_lock(&lock, K_FOREVER);
	if (connecting || cal_conn != NULL || !we_want_scan()) {
		k_mutex_unlock(&lock);
		return;
	}

	scan_stop_locked();
	connecting = true;

	bt_addr_le_to_str(addr, s, sizeof(s));
	LOG_INF("caliper: connecting to %s", s);

	int err = bt_conn_le_create(addr, BT_CONN_LE_CREATE_CONN, BT_LE_CONN_PARAM_DEFAULT,
				    &cal_conn);
	if (err) {
		LOG_WRN("caliper: connect failed (%d)", err);
		cal_conn = NULL;
		connecting = false;
		k_work_reschedule(&apply_work, K_SECONDS(1));
	}
	k_mutex_unlock(&lock);
}

/* A device's advert (connectable?) and scan response (name, HID?) arrive separately:
 * remember what each address has shown so far. */
struct cand {
	bool used;
	bool connectable;
	bool hid;
	bool logged;
	bt_addr_le_t addr;
	char name[32];
};

static struct cand cands[8];
static uint8_t cand_next;

static struct {
	uint32_t adverts;
	uint32_t hid;
	char last_name[32];
	int8_t last_rssi;
	bool any_hid;
} stats;

static struct cand *cand_get(const bt_addr_le_t *addr)
{
	for (int i = 0; i < ARRAY_SIZE(cands); i++) {
		if (cands[i].used && bt_addr_le_eq(&cands[i].addr, addr)) {
			return &cands[i];
		}
	}
	struct cand *c = &cands[cand_next];

	cand_next = (cand_next + 1) % ARRAY_SIZE(cands);
	memset(c, 0, sizeof(*c));
	c->used = true;
	c->addr = *addr;
	return c;
}

static void cal_check_adv(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
			  struct net_buf_simple *ad)
{
	stats.adverts++;

	if (have_bond) {
		/* the host resolves private addresses of bonded devices to their identity */
		if ((type == BT_GAP_ADV_TYPE_ADV_IND || type == BT_GAP_ADV_TYPE_ADV_DIRECT_IND) &&
		    bt_addr_le_eq(addr, &bond_addr)) {
			cal_connect(addr);
		}
		return;
	}

	if (type != BT_GAP_ADV_TYPE_ADV_IND && type != BT_GAP_ADV_TYPE_SCAN_RSP) {
		return;
	}

	struct adv_info info = {0};

	bt_data_parse(ad, adv_parse, &info);

	/* A scan response follows its advert within milliseconds, so a small rolling cache of
	 * recent addresses is enough to join the two. */
	struct cand *c = NULL;

	for (int i = 0; i < ARRAY_SIZE(cands); i++) {
		if (cands[i].used && bt_addr_le_eq(&cands[i].addr, addr)) {
			c = &cands[i];
		}
	}
	if (c == NULL) {
		if (type != BT_GAP_ADV_TYPE_ADV_IND && !info.hid) {
			return; /* scan response of a device whose advert was not kept */
		}
		c = cand_get(addr);
	}
	if (type == BT_GAP_ADV_TYPE_ADV_IND) {
		c->connectable = true;
	}
	if (info.hid) {
		c->hid = true;
	}
	if (info.name[0]) {
		strncpy(c->name, info.name, sizeof(c->name) - 1);
	}
	if (!c->hid) {
		return;
	}

	stats.hid++;
	stats.any_hid = true;
	stats.last_rssi = rssi;
	strncpy(stats.last_name, c->name, sizeof(stats.last_name) - 1);

	const char *why = NULL;

	if (!c->connectable) {
		why = "not connectable (yet)";
	} else if (rssi < CAL_PAIR_MIN_RSSI) {
		why = "too far (CAL_PAIR_MIN_RSSI)";
	} else if (sizeof(CAL_NAME_PREFIX) > 1 &&
		   strncmp(c->name, CAL_NAME_PREFIX, sizeof(CAL_NAME_PREFIX) - 1) != 0) {
		why = "name does not match CAL_NAME_PREFIX";
	}
	if (why != NULL) {
		if (!c->logged) {
			char s[BT_ADDR_LE_STR_LEN];

			bt_addr_le_to_str(addr, s, sizeof(s));
			LOG_INF("caliper: HID device '%s' %s rssi %d skipped: %s", c->name, s, rssi,
				why);
			c->logged = true;
		}
		return;
	}

	LOG_INF("caliper: new HID device '%s' rssi %d", c->name, rssi);
	cal_connect(addr);
}

/* every 30 s while searching: one line that says what the scanner sees */
static void status_fn(struct k_work *work)
{
	if (enabled && started && cal_conn == NULL && (window_open || hunting)) {
		LOG_INF("caliper: searching for %s; scanner %s; last 30 s: %u adverts, %u from HID "
			"devices%s%s",
			have_bond ? "the paired device" : "a new HID device",
			scanning ? (scanning_zmk ? "on (shared with halves)" : "on") : "OFF",
			stats.adverts, stats.hid, stats.any_hid ? ", last: " : "",
			stats.any_hid ? stats.last_name : "");
	}
	memset(&stats, 0, sizeof(stats));
	k_work_reschedule(k_work_delayable_from_work(work), K_SECONDS(30));
}

static K_WORK_DELAYABLE_DEFINE(status_work, status_fn);

static void scan_cb(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
		    struct net_buf_simple *ad)
{
	bt_le_scan_cb_t *z = zmk_cb;

	if (z != NULL) {
		struct net_buf_simple_state st;

		net_buf_simple_save(ad, &st);
		z(addr, rssi, type, ad);
		net_buf_simple_restore(ad, &st);

		if (!scanning) {
			return; /* ZMK stopped the scan to connect to a half: leave the radio to it */
		}
	}

	if (we_want_scan() && !connecting) {
		cal_check_adv(addr, rssi, type, ad);
	}
}

/* ---------------------------------------------------------------------------------------------
 * Connection events (called for every link; only ours is handled)
 * ------------------------------------------------------------------------------------------- */

static void on_connected(struct bt_conn *conn, uint8_t err)
{
	/* any new link (a half, the computer, ours): the radio is free again, rescan if needed */
	k_work_reschedule(&apply_work, K_MSEC(200));

	k_mutex_lock(&lock, K_FOREVER);
	if (conn != cal_conn) {
		k_mutex_unlock(&lock);
		return;
	}
	connecting = false;

	if (err) {
		LOG_WRN("caliper: connection failed (0x%02x)", err);
		bt_conn_unref(cal_conn);
		cal_conn = NULL;
		k_mutex_unlock(&lock);
		return;
	}
	k_mutex_unlock(&lock);

	LOG_INF("caliper: connected, asking for encryption");
	int e = bt_conn_set_security(conn, BT_SECURITY_L2);

	if (e) {
		LOG_WRN("caliper: encryption request failed (%d), trying without", e);
		cal_hogp_start(conn);
	}
}

static void on_disconnected(struct bt_conn *conn, uint8_t reason)
{
	k_mutex_lock(&lock, K_FOREVER);
	if (conn != cal_conn) {
		k_mutex_unlock(&lock);
		return;
	}
	LOG_INF("caliper: disconnected (0x%02x)", reason);
	cal_hogp_reset();
	cal_keys_release_all();
	ready = false;
	connecting = false;
	bt_conn_unref(cal_conn);
	cal_conn = NULL;
	k_mutex_unlock(&lock);

	k_work_reschedule(&apply_work, K_MSEC(200));
}

static void on_security_changed(struct bt_conn *conn, bt_security_t level,
				enum bt_security_err err)
{
	if (conn != cal_conn) {
		return;
	}
	if (err) {
		const char *hint = "";

		if (err == BT_SECURITY_ERR_PIN_OR_KEY_MISSING) {
			hint = ": the caliper lost its pairing, use &cal CAL_FORGET and pair again";
		} else if ((err == BT_SECURITY_ERR_AUTH_REQUIREMENT ||
			    err == BT_SECURITY_ERR_PAIR_NOT_SUPPORTED) &&
			   !IS_ENABLED(CONFIG_KORZ_CALIPER_LEGACY_PAIRING)) {
			hint = ": the device needs legacy pairing, see CONFIG_KORZ_CALIPER_LEGACY_PAIRING";
		}
		LOG_WRN("caliper: pairing/encryption failed (err %d)%s", err, hint);
		bt_conn_disconnect(conn, BT_HCI_ERR_AUTH_FAIL);
		return;
	}
	LOG_INF("caliper: encrypted (level %d)", level);
	cal_hogp_start(conn);
}

BT_CONN_CB_DEFINE(korz_caliper_conn_cb) = {
	.connected = on_connected,
	.disconnected = on_disconnected,
	.security_changed = on_security_changed,
};

/* ---------------------------------------------------------------------------------------------
 * Remembering the device
 * ------------------------------------------------------------------------------------------- */

void cal_link_setup_done(struct bt_conn *conn, bool ok)
{
	if (conn != cal_conn) {
		return;
	}
	if (!ok) {
		LOG_WRN("caliper: not usable as a keyboard, disconnecting");
		bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		return;
	}

	ready = true;
	notify();

	const bt_addr_le_t *dst = bt_conn_get_dst(conn);

	if (!have_bond || !bt_addr_le_eq(dst, &bond_addr)) {
		char s[BT_ADDR_LE_STR_LEN];

		bond_addr = *dst;
		have_bond = true;
		bt_addr_le_to_str(dst, s, sizeof(s));
		LOG_INF("caliper: remembered %s", s);
		settings_save_one("korz_cal/addr", &bond_addr, sizeof(bond_addr));
	}
	LOG_INF("caliper: ready");
}

static int settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	if (settings_name_steq(name, "addr", NULL) && len == sizeof(bond_addr)) {
		if (read_cb(cb_arg, &bond_addr, sizeof(bond_addr)) == sizeof(bond_addr)) {
			have_bond = true;
		}
	}
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(korz_cal, "korz_cal", NULL, settings_set, NULL, NULL);

static void window_open_locked(void)
{
	window_open = true;
#if CAL_SEARCH_MINUTES > 0
	k_work_reschedule(&window_work, K_MINUTES(CAL_SEARCH_MINUTES));
#endif
}

static void window_end_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	k_mutex_lock(&lock, K_FOREVER);
	window_open = false;
	LOG_INF("caliper: search window closed, resting");
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

static void hunt_end_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	k_mutex_lock(&lock, K_FOREVER);
	hunting = false;
	LOG_INF("caliper: hunt over");
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

void korz_caliper_hunt(uint32_t seconds)
{
	if (seconds == 0) { /* end a hunt now */
		k_work_cancel_delayable(&hunt_work);
		if (hunting) {
			hunt_end_fn(NULL);
		}
		return;
	}
	k_mutex_lock(&lock, K_FOREVER);
	hunting = true;
	LOG_INF("caliper: hunting for %u s", (unsigned int)seconds);
	k_mutex_unlock(&lock);
	k_work_reschedule(&hunt_work, K_SECONDS(seconds));
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

void korz_caliper_search(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	window_open_locked();
	LOG_INF("caliper: search window open (%d min)", CAL_SEARCH_MINUTES);
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

void korz_caliper_rest(void)
{
#if CAL_SEARCH_MINUTES > 0
	k_work_cancel_delayable(&window_work);
	window_end_fn(NULL);
#endif
}

void korz_caliper_forget(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	window_open_locked(); /* forgetting is for pairing a new one: look for it */
	if (have_bond) {
		LOG_INF("caliper: forgetting the paired device");
		bt_unpair(BT_ID_DEFAULT, &bond_addr); /* also drops the link if connected */
		have_bond = false;
		settings_delete("korz_cal/addr");
	} else if (cal_conn != NULL && !connecting) {
		bt_conn_disconnect(cal_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_MSEC(200));
}

void korz_caliper_set_enabled(bool on)
{
	k_mutex_lock(&lock, K_FOREVER);
	enabled = on;
	if (on) {
		window_open_locked();
	}
	LOG_INF("caliper: bridge %s", on ? "on" : "off");
	if (!on && cal_conn != NULL && !connecting) {
		bt_conn_disconnect(cal_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

/* ---------------------------------------------------------------------------------------------
 * Start
 * ------------------------------------------------------------------------------------------- */

static void start_fn(struct k_work *work)
{
	if (!bt_is_ready()) {
		k_work_reschedule(k_work_delayable_from_work(work), K_SECONDS(1));
		return;
	}
	LOG_INF("caliper: started, searching for %s (min rssi %d, name prefix '%s')",
		have_bond ? "the paired device" : "a new HID device", CAL_PAIR_MIN_RSSI,
		CAL_NAME_PREFIX);
	started = true;
#if CAL_SEARCH_MINUTES > 0
	if (CAL_SEARCH_AT_BOOT) {
		k_mutex_lock(&lock, K_FOREVER);
		window_open_locked();
		k_mutex_unlock(&lock);
	} else {
		LOG_INF("caliper: resting until the search key is pressed (&cal CAL_SEARCH)");
	}
#endif
	apply_fn(NULL);
	k_work_reschedule(&status_work, K_SECONDS(30));
}

static K_WORK_DELAYABLE_DEFINE(start_work, start_fn);

static int caliper_init(void)
{
	k_work_schedule(&start_work, K_MSEC(CAL_START_DELAY_MS));
	return 0;
}

SYS_INIT(caliper_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

/* ---------------------------------------------------------------------------------------------
 * Guard for ZMK's split central (only with CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING).
 * When any central-role link drops, ZMK queues "battery 0 %" for the half that owned it. For the
 * caliper's link there is no half, so the half number is invalid (-22 as uint8_t = 234) and ZMK
 * would write outside its battery table. Events from such numbers are dropped here.
 * ------------------------------------------------------------------------------------------- */
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
#include <zmk/split/central.h>
#include <zmk/split/transport/central.h>

int __real_zmk_split_transport_central_peripheral_event_handler(
	const struct zmk_split_transport_central *transport, uint8_t source,
	struct zmk_split_transport_peripheral_event ev);

int __wrap_zmk_split_transport_central_peripheral_event_handler(
	const struct zmk_split_transport_central *transport, uint8_t source,
	struct zmk_split_transport_peripheral_event ev)
{
	if (source >= ZMK_SPLIT_CENTRAL_PERIPHERAL_COUNT) {
		return 0;
	}
	return __real_zmk_split_transport_central_peripheral_event_handler(transport, source, ev);
}
#endif
