/*
 * korz-caliper: HID-over-GATT client (the part of a computer that talks to a Bluetooth keyboard).
 * Steps: find the HID service -> its characteristics -> their descriptors -> read each report's
 * id/type -> read the report map (how the reports are laid out) -> subscribe to input reports.
 * Each step runs on the system work queue; Bluetooth callbacks only store results.
 */
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/logging/log.h>
#include <string.h>

#include "caliper_internal.h"
#include "caliper_config_load.h" /* also reads config/caliper_config.h */

LOG_MODULE_DECLARE(korz_caliper, CONFIG_KORZ_CALIPER_LOG_LEVEL);

#define REPORT_TYPE_INPUT 1

struct report {
	uint16_t value_handle;
	uint16_t ccc_handle;
	uint16_t ref_handle;
	uint8_t props;
	uint8_t id;
	uint8_t type;
	uint8_t slot;
	struct bt_gatt_subscribe_params sub;
};

enum step {
	ST_IDLE,
	ST_SERVICE,
	ST_CHARS,
	ST_DESCS,
	ST_REFS,
	ST_MAP,
	ST_SUBSCRIBE,
	ST_DONE,
};

/* one client per device slot */
static struct client {
	struct bt_conn *conn;
	enum step step;
	bool failed;
	uint16_t start, end;
	uint16_t map_handle;
	struct report r[CAL_MAX_REPORTS];
	uint8_t count;
	uint16_t vals[32]; /* value handles of every characteristic in the service */
	uint8_t nvals;
	uint8_t ref_i;
	uint16_t map_len;
	bool map_truncated;
	uint8_t map[CAL_REPORT_MAP_SIZE];
} cl[CAL_SLOTS];

/* not cleared with the client: the Bluetooth stack may still read them after a disconnect */
static struct bt_gatt_discover_params disc_p[CAL_SLOTS];
static struct bt_gatt_read_params rd_p[CAL_SLOTS];

static struct k_work step_work[CAL_SLOTS];

static void step_fn(struct k_work *work);

static int init_work(void)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		k_work_init(&step_work[i], step_fn);
	}
	return 0;
}

SYS_INIT(init_work, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

/* the client of a connection (callbacks get the connection, not the slot) */
static struct client *client_of(struct bt_conn *conn)
{
	for (int i = 0; i < CAL_SLOTS; i++) {
		if (cl[i].conn == conn) {
			return &cl[i];
		}
	}
	return NULL;
}

#define SLOT_OF(c) ((int)((c) - cl))

static void next(struct client *c, enum step s)
{
	c->step = s;
	k_work_submit(&step_work[SLOT_OF(c)]);
}

static void fail(struct client *c, const char *what, int err)
{
	LOG_WRN("%s: %s failed (%d)", korz_caliper_slot_name(SLOT_OF(c)), what, err);
	c->failed = true;
	k_work_submit(&step_work[SLOT_OF(c)]);
}

/* --- discovery callbacks ------------------------------------------------------------------- */

static uint8_t service_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			  struct bt_gatt_discover_params *params)
{
	struct client *c = client_of(conn);

	if (c == NULL) {
		return BT_GATT_ITER_STOP;
	}
	if (attr == NULL) {
		if (c->start == 0) {
			fail(c, "finding the HID service", -ENOENT);
		}
		return BT_GATT_ITER_STOP;
	}
	const struct bt_gatt_service_val *svc = attr->user_data;

	c->start = attr->handle;
	c->end = svc->end_handle;
	LOG_DBG("slot %d: HID service 0x%04x-0x%04x", SLOT_OF(c), c->start, c->end);
	next(c, ST_CHARS);
	return BT_GATT_ITER_STOP;
}

static uint8_t chars_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			struct bt_gatt_discover_params *params)
{
	struct client *c = client_of(conn);

	if (c == NULL) {
		return BT_GATT_ITER_STOP;
	}
	if (attr == NULL) {
		next(c, ST_DESCS);
		return BT_GATT_ITER_STOP;
	}
	const struct bt_gatt_chrc *ch = attr->user_data;

	if (c->nvals < ARRAY_SIZE(c->vals)) {
		c->vals[c->nvals++] = ch->value_handle;
	}
	if (bt_uuid_cmp(ch->uuid, BT_UUID_HIDS_REPORT_MAP) == 0) {
		c->map_handle = ch->value_handle;
	} else if (bt_uuid_cmp(ch->uuid, BT_UUID_HIDS_REPORT) == 0) {
		if (c->count < ARRAY_SIZE(c->r)) {
			struct report *r = &c->r[c->count++];

			r->value_handle = ch->value_handle;
			r->props = ch->properties;
			r->slot = SLOT_OF(c);
		} else {
			LOG_WRN("slot %d: more reports than CAL_MAX_REPORTS (caliper_config.h)",
				SLOT_OF(c));
		}
	}
	return BT_GATT_ITER_CONTINUE;
}

/* A descriptor belongs to the characteristic whose value handle is the closest one before it.
 * Returns that characteristic if it is a report, NULL otherwise. */
static struct report *owner_of(struct client *c, uint16_t handle)
{
	uint16_t best = 0;

	for (int i = 0; i < c->nvals; i++) {
		if (c->vals[i] < handle && c->vals[i] > best) {
			best = c->vals[i];
		}
	}
	for (int i = 0; i < c->count; i++) {
		if (best != 0 && c->r[i].value_handle == best) {
			return &c->r[i];
		}
	}
	return NULL;
}

static uint8_t descs_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			struct bt_gatt_discover_params *params)
{
	struct client *c = client_of(conn);

	if (c == NULL) {
		return BT_GATT_ITER_STOP;
	}
	if (attr == NULL) {
		next(c, ST_REFS);
		return BT_GATT_ITER_STOP;
	}
	struct report *r = owner_of(c, attr->handle);

	if (r != NULL) {
		if (bt_uuid_cmp(attr->uuid, BT_UUID_HIDS_REPORT_REF) == 0 && r->ref_handle == 0) {
			r->ref_handle = attr->handle;
		} else if (bt_uuid_cmp(attr->uuid, BT_UUID_GATT_CCC) == 0 && r->ccc_handle == 0) {
			r->ccc_handle = attr->handle;
		}
	}
	return BT_GATT_ITER_CONTINUE;
}

/* --- reads --------------------------------------------------------------------------------- */

static uint8_t ref_read_cb(struct bt_conn *conn, uint8_t err, struct bt_gatt_read_params *params,
			   const void *data, uint16_t length)
{
	struct client *c = client_of(conn);

	if (c == NULL) {
		return BT_GATT_ITER_STOP;
	}
	if (err) {
		fail(c, "reading a report reference", err);
		return BT_GATT_ITER_STOP;
	}
	if (data != NULL) {
		if (length >= 2) {
			const uint8_t *d = data;

			c->r[c->ref_i].id = d[0];
			c->r[c->ref_i].type = d[1];
		}
		return BT_GATT_ITER_CONTINUE;
	}
	c->ref_i++;
	next(c, ST_REFS);
	return BT_GATT_ITER_STOP;
}

static uint8_t map_read_cb(struct bt_conn *conn, uint8_t err, struct bt_gatt_read_params *params,
			   const void *data, uint16_t length)
{
	struct client *c = client_of(conn);

	if (c == NULL) {
		return BT_GATT_ITER_STOP;
	}
	if (err) {
		fail(c, "reading the report map", err);
		return BT_GATT_ITER_STOP;
	}
	if (data != NULL) {
		uint16_t room = sizeof(c->map) - c->map_len;
		uint16_t n = MIN(room, length);

		memcpy(&c->map[c->map_len], data, n);
		c->map_len += n;
		if (n < length) {
			c->map_truncated = true;
			return BT_GATT_ITER_STOP; /* no NULL call follows a STOP */
		}
		return BT_GATT_ITER_CONTINUE;
	}
	next(c, ST_SUBSCRIBE);
	return BT_GATT_ITER_STOP;
}

/* --- notifications ------------------------------------------------------------------------- */

static uint8_t notify_cb(struct bt_conn *conn, struct bt_gatt_subscribe_params *params,
			 const void *data, uint16_t length)
{
	if (data == NULL) {
		return BT_GATT_ITER_STOP; /* unsubscribed */
	}
	struct report *r = CONTAINER_OF(params, struct report, sub);

	cal_keys_report(r->slot, r->id, data, length);
	return BT_GATT_ITER_CONTINUE;
}

/* --- the steps ----------------------------------------------------------------------------- */

static void step_fn(struct k_work *work)
{
	struct client *c = &cl[work - step_work];
	struct bt_conn *conn = c->conn;
	int slot = SLOT_OF(c);
	int err = 0;

	if (conn == NULL) {
		return;
	}
	if (c->failed) {
		c->step = ST_IDLE;
		cal_link_setup_done(slot, conn, false);
		return;
	}

	switch (c->step) {
	case ST_SERVICE:
		disc_p[slot] = (struct bt_gatt_discover_params){
			.uuid = BT_UUID_HIDS,
			.func = service_cb,
			.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE,
			.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE,
			.type = BT_GATT_DISCOVER_PRIMARY,
		};
		err = bt_gatt_discover(conn, &disc_p[slot]);
		break;

	case ST_CHARS:
		disc_p[slot] = (struct bt_gatt_discover_params){
			.uuid = NULL,
			.func = chars_cb,
			.start_handle = c->start + 1,
			.end_handle = c->end,
			.type = BT_GATT_DISCOVER_CHARACTERISTIC,
		};
		err = bt_gatt_discover(conn, &disc_p[slot]);
		break;

	case ST_DESCS:
		if (c->count == 0) {
			fail(c, "finding HID reports", -ENOENT);
			return;
		}
		disc_p[slot] = (struct bt_gatt_discover_params){
			.uuid = NULL,
			.func = descs_cb,
			.start_handle = c->start + 1,
			.end_handle = c->end,
			.type = BT_GATT_DISCOVER_DESCRIPTOR,
		};
		err = bt_gatt_discover(conn, &disc_p[slot]);
		break;

	case ST_REFS:
		while (c->ref_i < c->count && c->r[c->ref_i].ref_handle == 0) {
			c->ref_i++; /* no reference: id 0, type unknown */
		}
		if (c->ref_i >= c->count) {
			next(c, ST_MAP);
			return;
		}
		rd_p[slot] = (struct bt_gatt_read_params){
			.func = ref_read_cb,
			.handle_count = 1,
			.single = {.handle = c->r[c->ref_i].ref_handle, .offset = 0},
		};
		err = bt_gatt_read(conn, &rd_p[slot]);
		break;

	case ST_MAP:
		if (c->map_handle == 0) {
			LOG_WRN("slot %d: no report map, assuming a standard keyboard report", slot);
			next(c, ST_SUBSCRIBE);
			return;
		}
		c->map_len = 0;
		rd_p[slot] = (struct bt_gatt_read_params){
			.func = map_read_cb,
			.handle_count = 1,
			.single = {.handle = c->map_handle, .offset = 0},
		};
		err = bt_gatt_read(conn, &rd_p[slot]);
		break;

	case ST_SUBSCRIBE: {
		int keyboards;

		if (c->map_truncated) {
			LOG_WRN("slot %d: report map larger than CAL_REPORT_MAP_SIZE "
				"(caliper_config.h), reading only the start", slot);
		}
		LOG_HEXDUMP_DBG(c->map, c->map_len, "report map");
		keyboards = cal_keys_parse_map(slot, c->map, c->map_len);
		LOG_INF("%s: %d report(s), %d keyboard layout(s) in the report map",
			korz_caliper_slot_name(slot), c->count, keyboards);

		int subscribed = 0;

		for (int i = 0; i < c->count; i++) {
			struct report *r = &c->r[i];

			/* inputs only; a report without a reference is taken if it can notify */
			bool input = r->ref_handle ? r->type == REPORT_TYPE_INPUT
						   : (r->props & BT_GATT_CHRC_NOTIFY);

			if (!input || r->ccc_handle == 0 || !(r->props & BT_GATT_CHRC_NOTIFY)) {
				continue;
			}
			r->sub.notify = notify_cb;
			r->sub.value = BT_GATT_CCC_NOTIFY;
			r->sub.value_handle = r->value_handle;
			r->sub.ccc_handle = r->ccc_handle;
			atomic_set_bit(r->sub.flags, BT_GATT_SUBSCRIBE_FLAG_VOLATILE);

			int e = bt_gatt_subscribe(conn, &r->sub);

			if (e && e != -EALREADY) {
				LOG_WRN("slot %d: subscribe to report id %d failed (%d)", slot, r->id,
					e);
				continue;
			}
			LOG_DBG("slot %d: subscribed to report id %d (handle 0x%04x)", slot, r->id,
				r->value_handle);
			subscribed++;
		}
		c->step = ST_DONE;
		cal_link_setup_done(slot, conn, subscribed > 0);
		return;
	}

	default:
		return;
	}

	if (err) {
		fail(c, "a GATT request", err);
	}
}

/* --- entry points -------------------------------------------------------------------------- */

void cal_hogp_start(uint8_t slot, struct bt_conn *conn)
{
	struct client *c = &cl[slot];

	if (c->conn == conn && c->step != ST_IDLE) {
		return; /* already running (encryption changed again) */
	}
	cal_hogp_reset(slot);
	c->conn = conn;
	LOG_INF("%s: reading its HID description", korz_caliper_slot_name(slot));
	next(c, ST_SERVICE);
}

void cal_hogp_reset(uint8_t slot)
{
	static struct k_work_sync sync;

	/* called from Bluetooth callbacks, never from the work queue itself */
	k_work_cancel_sync(&step_work[slot], &sync);
	memset(&cl[slot], 0, sizeof(cl[slot]));
	cal_keys_layout_reset(slot);
}
