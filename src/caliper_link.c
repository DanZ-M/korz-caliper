/*
 * korz-caliper: finds, connects, pairs and remembers Bluetooth HID devices (device slots: the
 * caliper, a numpad, ...).
 *
 * One radio scanner, many users: ZMK's split central scans for the halves, this module scans for
 * the devices of its slots. ZMK's calls to bt_le_scan_start/stop are wrapped (see CMakeLists.txt)
 * so that one scan serves all, every advertisement goes to ZMK first, and a stop is real when
 * either side needs to open a connection (the radio cannot scan and connect at the same time).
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
#include <stdio.h>
#include <string.h>

#include "caliper_internal.h"
#include "caliper_config_load.h"

LOG_MODULE_REGISTER(korz_caliper, CONFIG_KORZ_CALIPER_LOG_LEVEL);

#define MS_TO_SCAN_UNITS(ms) ((ms) * 8 / 5) /* 0.625 ms units */

/* ---------------------------------------------------------------------------------------------
 * Slots
 * ------------------------------------------------------------------------------------------- */

struct slot {
	bool enabled;
	bool always;      /* a paired device is looked for all the time, window or not */
	bool window_open; /* a search window is open (always, with CAL_SEARCH_MINUTES 0) */
	bool hunting;     /* a hunt is on: harder scan, even with the window closed */
	bool connecting;  /* bt_conn_le_create sent, waiting for the result */
	bool ready;       /* reports are coming */
	bool have_bond;
	bt_addr_le_t bond;
	struct bt_conn *conn; /* the link (also while it is being created) */
	struct k_work_delayable window_work;
	struct k_work_delayable hunt_work;
};

static struct slot sl[CAL_SLOTS] = {
	[0 ... CAL_SLOTS - 1] = {.enabled = true, .window_open = (CAL_SEARCH_MINUTES == 0)},
};

/* CAL_SLOT_n_ALWAYS: the start value; what the user chose later is saved and wins */
/* CAL_SLOT_n_CONNFIX: ask the device for connection values Bluetooth accepts (the numpad asks
 * for latency 100 with a timeout of 300 ms, which is invalid) */
static const bool slot_connfix[] = {CAL_SLOT_0_CONNFIX, CAL_SLOT_1_CONNFIX, CAL_SLOT_2_CONNFIX,
				    CAL_SLOT_3_CONNFIX};
static bool always_saved[CAL_SLOTS]; /* a saved choice exists */
static const bool always_default[] = {CAL_SLOT_0_ALWAYS, CAL_SLOT_1_ALWAYS, CAL_SLOT_2_ALWAYS,
				      CAL_SLOT_3_ALWAYS};

static const char *const slot_names[] = {CAL_SLOT_0_NAME, CAL_SLOT_1_NAME, CAL_SLOT_2_NAME,
					 CAL_SLOT_3_NAME};
static const char *const slot_prefix[] = {CAL_SLOT_0_PREFIX, CAL_SLOT_1_PREFIX,
					  CAL_SLOT_2_PREFIX, CAL_SLOT_3_PREFIX};

static K_MUTEX_DEFINE(lock);
static bool started; /* CAL_START_DELAY_MS has passed */

/* scanner sharing */
static bt_le_scan_cb_t *zmk_cb; /* non-NULL: ZMK's split central wants a scan */
static struct bt_le_scan_param zmk_param;
static bool scanning;      /* the real scanner is running */
static bool scanning_zmk;  /* ... with ZMK's parameters */
static bool scanning_us;   /* ... active, for the devices */
static bool scanning_hunt; /* ... with the hunt parameters */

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
static void hunt_end_fn(struct k_work *work);

ZMK_EVENT_IMPL(korz_caliper_changed);

static int slot_index(const struct slot *s) { return s - sl; }

static const char *sname(const struct slot *s) { return slot_names[slot_index(s)]; }

const char *korz_caliper_slot_name(uint8_t slot)
{
	return slot < CAL_SLOTS ? slot_names[slot] : "?";
}

uint8_t korz_caliper_slot_count(void) { return CAL_SLOTS; }

/* The slot that owns a connection, NULL for any other link (halves, the computer). */
static struct slot *slot_of_conn(const struct bt_conn *conn)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		if (sl[i].conn != NULL && sl[i].conn == conn) {
			return &sl[i];
		}
	}
	return NULL;
}

static bool slot_wants(const struct slot *s)
{
	return s->enabled && started && s->conn == NULL &&
	       (s->window_open || s->hunting || (s->always && s->have_bond));
}

static bool any_wants(void)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		if (slot_wants(&sl[i])) {
			return true;
		}
	}
	return false;
}

static bool any_hunting(void)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		if (slot_wants(&sl[i]) && sl[i].hunting) {
			return true;
		}
	}
	return false;
}

static bool any_connecting(void)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		if (sl[i].connecting) {
			return true;
		}
	}
	return false;
}

/* ---------------------------------------------------------------------------------------------
 * Public state
 * ------------------------------------------------------------------------------------------- */

static enum korz_caliper_state state_of(const struct slot *s)
{
	if (!s->enabled) {
		return KORZ_CALIPER_OFF;
	}
	if (s->ready) {
		return KORZ_CALIPER_READY;
	}
	if (s->conn != NULL && !s->connecting) {
		return KORZ_CALIPER_SETUP;
	}
	if (s->hunting) {
		return KORZ_CALIPER_HUNTING;
	}
	if (!s->window_open && !(s->always && s->have_bond)) {
		return KORZ_CALIPER_RESTING;
	}
	return KORZ_CALIPER_SEARCHING;
}

/* tell displays and lights when what they show has changed (state or on/off) */
static void notify(const struct slot *s)
{
	static int last_state[CAL_SLOTS];
	static int last_enabled[CAL_SLOTS];
	static bool first = true;
	int i = slot_index(s);
	enum korz_caliper_state st = state_of(s);

	if (first) {
		for (int k = 0; k < CAL_SLOTS; k++) {
			last_state[k] = last_enabled[k] = -1;
		}
		first = false;
	}
	if ((int)st == last_state[i] && (int)s->enabled == last_enabled[i]) {
		return;
	}
	last_state[i] = st;
	last_enabled[i] = s->enabled;
	raise_korz_caliper_changed(
		(struct korz_caliper_changed){.state = st, .enabled = s->enabled, .slot = i});
}

static void notify_all(void)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		notify(&sl[i]);
	}
}

int __real_bt_le_scan_start(const struct bt_le_scan_param *param, bt_le_scan_cb_t cb);
int __real_bt_le_scan_stop(void);

enum korz_caliper_state korz_caliper_slot_state(uint8_t slot)
{
	return slot < CAL_SLOTS ? state_of(&sl[slot]) : KORZ_CALIPER_OFF;
}

bool korz_caliper_slot_is_paired(uint8_t slot) { return slot < CAL_SLOTS && sl[slot].have_bond; }
bool korz_caliper_slot_is_enabled(uint8_t slot) { return slot < CAL_SLOTS && sl[slot].enabled; }
bool korz_caliper_slot_is_always(uint8_t slot) { return slot < CAL_SLOTS && sl[slot].always; }

enum korz_caliper_state korz_caliper_state(void) { return korz_caliper_slot_state(0); }
bool korz_caliper_is_paired(void) { return korz_caliper_slot_is_paired(0); }
bool korz_caliper_is_enabled(void) { return korz_caliper_slot_is_enabled(0); }

/* ---------------------------------------------------------------------------------------------
 * Scanner
 * ------------------------------------------------------------------------------------------- */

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

/* Start, change or stop the real scanner to match what ZMK and the devices need. */
static int apply_locked(void)
{
	bool for_zmk = zmk_cb != NULL;
	bool for_us = any_wants();

	if (any_connecting()) {
		return 0; /* radio busy opening a link; on_connected() comes back here */
	}
	if (!for_zmk && !for_us) {
		scan_stop_locked();
		return 0;
	}
	bool hunt = for_us && any_hunting();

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
	notify_all();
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
 * Recognising the devices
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

static void cal_connect(struct slot *s, const bt_addr_le_t *addr)
{
	char str[BT_ADDR_LE_STR_LEN];

	k_mutex_lock(&lock, K_FOREVER);
	if (any_connecting() || s->conn != NULL || !slot_wants(s)) {
		k_mutex_unlock(&lock);
		return;
	}

	scan_stop_locked();
	s->connecting = true;

	bt_addr_le_to_str(addr, str, sizeof(str));
	LOG_INF("%s: connecting to %s", sname(s), str);

	int err = bt_conn_le_create(addr, BT_CONN_LE_CREATE_CONN, BT_LE_CONN_PARAM_DEFAULT,
				    &s->conn);
	if (err) {
		LOG_WRN("%s: connect failed (%d)", sname(s), err);
		s->conn = NULL;
		s->connecting = false;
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

static bool prefix_ok(int slot, const char *name)
{
	size_t n = strlen(slot_prefix[slot]);

	return n == 0 || strncmp(name, slot_prefix[slot], n) == 0;
}

static void cal_check_adv(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
			  struct net_buf_simple *ad)
{
	stats.adverts++;

	/* a paired device comes back: the host resolves private addresses of bonded devices to
	 * their identity */
	bool known = false;

	for (int i = 0; i < CAL_SLOTS; i++) {
		if (sl[i].have_bond && bt_addr_le_eq(addr, &sl[i].bond)) {
			known = true;
			if (slot_wants(&sl[i]) && (type == BT_GAP_ADV_TYPE_ADV_IND ||
						   type == BT_GAP_ADV_TYPE_ADV_DIRECT_IND)) {
				cal_connect(&sl[i], addr);
			}
		}
	}
	if (known) {
		return; /* never a new device */
	}

	/* a new device is only for a slot that has no pairing and is searching */
	bool open_slot = false;

	for (int i = 0; i < CAL_SLOTS; i++) {
		if (!sl[i].have_bond && slot_wants(&sl[i])) {
			open_slot = true;
		}
	}
	if (!open_slot) {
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

	/* the first searching slot without a pairing whose name filter fits */
	int pick = -1;

	for (int i = 0; i < CAL_SLOTS; i++) {
		if (!sl[i].have_bond && slot_wants(&sl[i]) && prefix_ok(i, c->name)) {
			pick = i;
			break;
		}
	}

	const char *why = NULL;

	if (!c->connectable) {
		why = "not connectable (yet)";
	} else if (rssi < CAL_PAIR_MIN_RSSI) {
		why = "too far (CAL_PAIR_MIN_RSSI)";
	} else if (pick < 0) {
		why = "name does not match a searching slot's prefix (CAL_SLOT_n_PREFIX)";
	}
	if (why != NULL) {
		if (!c->logged) {
			char str[BT_ADDR_LE_STR_LEN];

			bt_addr_le_to_str(addr, str, sizeof(str));
			LOG_INF("HID device '%s' %s rssi %d skipped: %s", c->name, str, rssi, why);
			c->logged = true;
		}
		return;
	}

	LOG_INF("%s: new HID device '%s' rssi %d", sname(&sl[pick]), c->name, rssi);
	cal_connect(&sl[pick], addr);
}

/* every 30 s while searching: one line that says what the scanner sees */
static void status_fn(struct k_work *work)
{
	char who[64] = "";
	size_t n = 0;

	for (int i = 0; i < CAL_SLOTS; i++) {
		if (slot_wants(&sl[i]) && n < sizeof(who) - 16) {
			n += snprintf(who + n, sizeof(who) - n, "%s%s%s", n ? ", " : "",
				      slot_names[i], sl[i].have_bond ? "" : " (new)");
			n = MIN(n, sizeof(who) - 1);
		}
	}
	if (n > 0) {
		LOG_INF("searching for %s; scanner %s; last 30 s: %u adverts, %u from HID "
			"devices%s%s",
			who,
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

	if (any_wants() && !any_connecting()) {
		cal_check_adv(addr, rssi, type, ad);
	}
}

/* ---------------------------------------------------------------------------------------------
 * Connection events (called for every link; only the slots' are handled)
 * ------------------------------------------------------------------------------------------- */

static void on_connected(struct bt_conn *conn, uint8_t err)
{
	/* any new link (a half, the computer, a device): the radio is free again, rescan if needed */
	k_work_reschedule(&apply_work, K_MSEC(200));

	k_mutex_lock(&lock, K_FOREVER);
	struct slot *s = slot_of_conn(conn);

	if (s == NULL) {
		k_mutex_unlock(&lock);
		return;
	}
	s->connecting = false;

	if (err) {
		LOG_WRN("%s: connection failed (0x%02x)", sname(s), err);
		bt_conn_unref(s->conn);
		s->conn = NULL;
		k_mutex_unlock(&lock);
		return;
	}
	k_mutex_unlock(&lock);

	LOG_INF("%s: connected, asking for encryption", sname(s));
	int e = bt_conn_set_security(conn, BT_SECURITY_L2);

	if (e) {
		LOG_WRN("%s: encryption request failed (%d), trying without", sname(s), e);
		cal_hogp_start(slot_index(s), conn);
	}
}

static void on_disconnected(struct bt_conn *conn, uint8_t reason)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct slot *s = slot_of_conn(conn);

	if (s == NULL) {
		k_mutex_unlock(&lock);
		return;
	}
	LOG_INF("%s: disconnected (0x%02x)", sname(s), reason);
	cal_hogp_reset(slot_index(s));
	cal_keys_release_all(slot_index(s));
	s->ready = false;
	s->connecting = false;
	bt_conn_unref(s->conn);
	s->conn = NULL;
	k_mutex_unlock(&lock);

	k_work_reschedule(&apply_work, K_MSEC(200));
}

static void on_security_changed(struct bt_conn *conn, bt_security_t level,
				enum bt_security_err err)
{
	struct slot *s = slot_of_conn(conn);

	if (s == NULL) {
		return;
	}
	if (err) {
		const char *hint = "";

		if (err == BT_SECURITY_ERR_PIN_OR_KEY_MISSING) {
			hint = ": it lost its pairing, use &cal CAL_FORGET (for this slot) and pair "
			       "again";
		} else if ((err == BT_SECURITY_ERR_AUTH_REQUIREMENT ||
			    err == BT_SECURITY_ERR_PAIR_NOT_SUPPORTED) &&
			   !IS_ENABLED(CONFIG_KORZ_CALIPER_LEGACY_PAIRING)) {
			hint = ": the device needs legacy pairing, see CONFIG_KORZ_CALIPER_LEGACY_PAIRING";
		}
		LOG_WRN("%s: pairing/encryption failed (err %d)%s", sname(s), err, hint);
		bt_conn_disconnect(conn, BT_HCI_ERR_AUTH_FAIL);
		return;
	}
	LOG_INF("%s: encrypted (level %d)", sname(s), level);
	cal_hogp_start(slot_index(s), conn);
}

BT_CONN_CB_DEFINE(korz_caliper_conn_cb) = {
	.connected = on_connected,
	.disconnected = on_disconnected,
	.security_changed = on_security_changed,
};

/* ---------------------------------------------------------------------------------------------
 * Remembering the devices (slot 0: "korz_cal/addr", the others "korz_cal/addr1" ...)
 * ------------------------------------------------------------------------------------------- */

static void settings_key(int slot, char *out, size_t len)
{
	if (slot == 0) {
		snprintf(out, len, "korz_cal/addr");
	} else {
		snprintf(out, len, "korz_cal/addr%d", slot);
	}
}

void cal_link_setup_done(uint8_t slot, struct bt_conn *conn, bool ok)
{
	struct slot *s = &sl[slot];

	if (conn != s->conn) {
		return;
	}
	if (!ok) {
		LOG_WRN("%s: not usable as a keyboard, disconnecting", sname(s));
		bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		return;
	}

	s->ready = true;
	notify(s);

	if (slot_connfix[slot]) {
		struct bt_le_conn_param cp = {
			.interval_min = CAL_CONN_INTERVAL_MIN_MS * 4 / 5,
			.interval_max = (CAL_CONN_INTERVAL_MAX_MS * 4 + 4) / 5,
			.latency = CAL_CONN_LATENCY,
			.timeout = CAL_CONN_TIMEOUT_MS / 10,
		};
		int err = bt_conn_le_param_update(conn, &cp);

		LOG_INF("%s: asked for interval %d-%d ms, latency %d, timeout %d ms (%d)", sname(s),
			CAL_CONN_INTERVAL_MIN_MS, CAL_CONN_INTERVAL_MAX_MS, CAL_CONN_LATENCY,
			CAL_CONN_TIMEOUT_MS, err);
	}

	const bt_addr_le_t *dst = bt_conn_get_dst(conn);

	if (!s->have_bond || !bt_addr_le_eq(dst, &s->bond)) {
		char str[BT_ADDR_LE_STR_LEN];
		char key[24];

		s->bond = *dst;
		s->have_bond = true;
		bt_addr_le_to_str(dst, str, sizeof(str));
		LOG_INF("%s: remembered %s", sname(s), str);
		settings_key(slot, key, sizeof(key));
		settings_save_one(key, &s->bond, sizeof(s->bond));
	}
	LOG_INF("%s: ready", sname(s));
}

static int settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	int slot = -1;

	if (strncmp(name, "always", 6) == 0 && name[6] >= '0' && name[6] <= '9' && name[7] == '\0') {
		uint8_t v = 0;
		int n = name[6] - '0';

		if (n < CAL_SLOTS && len == 1 && read_cb(cb_arg, &v, 1) == 1) {
			sl[n].always = v != 0;
			always_saved[n] = true;
		}
		return 0;
	}
	if (strcmp(name, "addr") == 0) {
		slot = 0;
	} else if (strncmp(name, "addr", 4) == 0 && name[4] >= '1' && name[4] <= '9' &&
		   name[5] == '\0') {
		slot = name[4] - '0';
	}
	if (slot >= 0 && slot < CAL_SLOTS && len == sizeof(sl[slot].bond)) {
		if (read_cb(cb_arg, &sl[slot].bond, sizeof(sl[slot].bond)) ==
		    sizeof(sl[slot].bond)) {
			sl[slot].have_bond = true;
		}
	}
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(korz_cal, "korz_cal", NULL, settings_set, NULL, NULL);

/* ---------------------------------------------------------------------------------------------
 * Commands
 * ------------------------------------------------------------------------------------------- */

static void window_open_locked(struct slot *s)
{
	s->window_open = true;
#if CAL_SEARCH_MINUTES > 0
	k_work_reschedule(&s->window_work, K_MINUTES(CAL_SEARCH_MINUTES));
#endif
}

/* The user chose a slot to pair a new device: the other slots without a pairing stop looking, so
 * they cannot take the device (slot 0 would, being first, while its boot window is open). */
static void claim_pairing_locked(struct slot *target)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		struct slot *o = &sl[i];

		if (o != target && !o->have_bond && o->window_open) {
			k_work_cancel_delayable(&o->window_work);
			o->window_open = false;
			LOG_INF("%s: search closed, %s is being paired", sname(o), sname(target));
		}
	}
}

static void window_end_fn(struct k_work *work)
{
	struct slot *s = CONTAINER_OF(k_work_delayable_from_work(work), struct slot, window_work);

	k_mutex_lock(&lock, K_FOREVER);
	s->window_open = false;
	LOG_INF("%s: search window closed, resting", sname(s));
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

static void hunt_end(struct slot *s)
{
	k_mutex_lock(&lock, K_FOREVER);
	s->hunting = false;
	LOG_INF("%s: hunt over", sname(s));
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

static void hunt_end_fn(struct k_work *work)
{
	hunt_end(CONTAINER_OF(k_work_delayable_from_work(work), struct slot, hunt_work));
}

void korz_caliper_slot_hunt(uint8_t slot, uint32_t seconds)
{
	if (slot >= CAL_SLOTS) {
		return;
	}
	struct slot *s = &sl[slot];

	if (seconds == 0) { /* end a hunt now */
		k_work_cancel_delayable(&s->hunt_work);
		if (s->hunting) {
			hunt_end(s);
		}
		return;
	}
	k_mutex_lock(&lock, K_FOREVER);
	s->hunting = true;
	LOG_INF("%s: hunting for %u s", sname(s), (unsigned int)seconds);
	k_mutex_unlock(&lock);
	k_work_reschedule(&s->hunt_work, K_SECONDS(seconds));
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

void korz_caliper_slot_search(uint8_t slot)
{
	if (slot >= CAL_SLOTS) {
		return;
	}
	struct slot *s = &sl[slot];

	k_mutex_lock(&lock, K_FOREVER);
	if (!s->have_bond) {
		claim_pairing_locked(s);
	}
	window_open_locked(s);
	LOG_INF("%s: search window open (%d min)", sname(s), CAL_SEARCH_MINUTES);
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

void korz_caliper_slot_rest(uint8_t slot)
{
	ARG_UNUSED(slot);
#if CAL_SEARCH_MINUTES > 0
	if (slot >= CAL_SLOTS) {
		return;
	}
	k_work_cancel_delayable(&sl[slot].window_work);
	window_end_fn(&sl[slot].window_work.work);
#endif
}

void korz_caliper_slot_forget(uint8_t slot)
{
	if (slot >= CAL_SLOTS) {
		return;
	}
	struct slot *s = &sl[slot];

	k_mutex_lock(&lock, K_FOREVER);
	/* forgetting only forgets: the device may still be on and would be taken straight back.
	 * Pairing a new one is the search key's job. */
	k_work_cancel_delayable(&s->window_work);
	s->window_open = false;
	if (s->have_bond) {
		char key[24];

		LOG_INF("%s: forgetting the paired device", sname(s));
		bt_unpair(BT_ID_DEFAULT, &s->bond); /* also drops the link if connected */
		s->have_bond = false;
		settings_key(slot, key, sizeof(key));
		settings_delete(key);
	} else if (s->conn != NULL && !s->connecting) {
		bt_conn_disconnect(s->conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_MSEC(200));
}

void korz_caliper_slot_set_always(uint8_t slot, bool on)
{
	if (slot >= CAL_SLOTS) {
		return;
	}
	struct slot *s = &sl[slot];
	char key[24];
	uint8_t v = on;

	k_mutex_lock(&lock, K_FOREVER);
	s->always = on;
	LOG_INF("%s: look for the device %s", sname(s), on ? "all the time" : "only in a search window");
	snprintf(key, sizeof(key), "korz_cal/always%d", slot);
	settings_save_one(key, &v, 1);
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
	notify(s);
}

void korz_caliper_slot_set_enabled(uint8_t slot, bool on)
{
	if (slot >= CAL_SLOTS) {
		return;
	}
	struct slot *s = &sl[slot];

	k_mutex_lock(&lock, K_FOREVER);
	s->enabled = on;
	if (on) {
		window_open_locked(s);
	}
	LOG_INF("%s: bridge %s", sname(s), on ? "on" : "off");
	if (!on && s->conn != NULL && !s->connecting) {
		bt_conn_disconnect(s->conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
	k_mutex_unlock(&lock);
	k_work_reschedule(&apply_work, K_NO_WAIT);
}

/* the original single-device calls: slot 0 */
void korz_caliper_hunt(uint32_t seconds) { korz_caliper_slot_hunt(0, seconds); }
void korz_caliper_search(void) { korz_caliper_slot_search(0); }
void korz_caliper_rest(void) { korz_caliper_slot_rest(0); }
void korz_caliper_forget(void) { korz_caliper_slot_forget(0); }
void korz_caliper_set_enabled(bool on) { korz_caliper_slot_set_enabled(0, on); }

/* ---------------------------------------------------------------------------------------------
 * Start
 * ------------------------------------------------------------------------------------------- */

static void start_fn(struct k_work *work)
{
	if (!bt_is_ready()) {
		k_work_reschedule(k_work_delayable_from_work(work), K_SECONDS(1));
		return;
	}
	started = true;
	for (int i = 0; i < CAL_SLOTS; i++) {
		if (!always_saved[i]) {
			sl[i].always = always_default[i];
		}
		LOG_INF("%s: started, slot %d, %s (min rssi %d, name prefix '%s')", slot_names[i], i,
			sl[i].have_bond ? "paired" : "no device yet", CAL_PAIR_MIN_RSSI,
			slot_prefix[i]);
	}
#if CAL_SEARCH_MINUTES > 0
	if (CAL_SEARCH_AT_BOOT) {
		k_mutex_lock(&lock, K_FOREVER);
		for (int i = 0; i < CAL_SLOTS; i++) {
			/* a paired slot looks for its device; of the unpaired ones only slot 0 does
			 * (the others wait for &cal CAL_SLOT(n, CAL_SEARCH), so they do not take the
			 * caliper) */
			if (sl[i].have_bond || i == 0) {
				window_open_locked(&sl[i]);
			} else {
				LOG_INF("%s: resting until its search key is pressed", slot_names[i]);
			}
		}
		k_mutex_unlock(&lock);
	} else {
		LOG_INF("resting until a search key is pressed (&cal CAL_SEARCH)");
	}
#endif
	apply_fn(NULL);
	k_work_reschedule(&status_work, K_SECONDS(30));
}

static K_WORK_DELAYABLE_DEFINE(start_work, start_fn);

static int caliper_init(void)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		k_work_init_delayable(&sl[i].window_work, window_end_fn);
		k_work_init_delayable(&sl[i].hunt_work, hunt_end_fn);
	}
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
