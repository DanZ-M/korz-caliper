/*
 * korz-caliper: HID-over-GATT client (the part of a computer that talks to a Bluetooth keyboard).
 * Steps: find the HID service -> its characteristics -> their descriptors -> read each report's
 * id/type -> read the report map (how the reports are laid out) -> subscribe to input reports.
 * Each step runs on the system work queue; Bluetooth callbacks only store results.
 */
#include <zephyr/kernel.h>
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

static struct {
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
} h;

static struct bt_gatt_discover_params disc;
static struct bt_gatt_read_params rd;

static void step_fn(struct k_work *work);
static K_WORK_DEFINE(step_work, step_fn);

static void next(enum step s)
{
	h.step = s;
	k_work_submit(&step_work);
}

static void fail(const char *what, int err)
{
	LOG_WRN("caliper: %s failed (%d)", what, err);
	h.failed = true;
	k_work_submit(&step_work);
}

/* --- discovery callbacks ------------------------------------------------------------------- */

static uint8_t service_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			  struct bt_gatt_discover_params *params)
{
	if (attr == NULL) {
		if (h.start == 0) {
			fail("finding the HID service", -ENOENT);
		}
		return BT_GATT_ITER_STOP;
	}
	const struct bt_gatt_service_val *svc = attr->user_data;

	h.start = attr->handle;
	h.end = svc->end_handle;
	LOG_DBG("caliper: HID service 0x%04x-0x%04x", h.start, h.end);
	next(ST_CHARS);
	return BT_GATT_ITER_STOP;
}

static uint8_t chars_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			struct bt_gatt_discover_params *params)
{
	if (attr == NULL) {
		next(ST_DESCS);
		return BT_GATT_ITER_STOP;
	}
	const struct bt_gatt_chrc *c = attr->user_data;

	if (h.nvals < ARRAY_SIZE(h.vals)) {
		h.vals[h.nvals++] = c->value_handle;
	}
	if (bt_uuid_cmp(c->uuid, BT_UUID_HIDS_REPORT_MAP) == 0) {
		h.map_handle = c->value_handle;
	} else if (bt_uuid_cmp(c->uuid, BT_UUID_HIDS_REPORT) == 0) {
		if (h.count < ARRAY_SIZE(h.r)) {
			struct report *r = &h.r[h.count++];

			r->value_handle = c->value_handle;
			r->props = c->properties;
		} else {
			LOG_WRN("caliper: more reports than CAL_MAX_REPORTS (caliper_config.h)");
		}
	}
	return BT_GATT_ITER_CONTINUE;
}

/* A descriptor belongs to the characteristic whose value handle is the closest one before it.
 * Returns that characteristic if it is a report, NULL otherwise. */
static struct report *owner_of(uint16_t handle)
{
	uint16_t best = 0;

	for (int i = 0; i < h.nvals; i++) {
		if (h.vals[i] < handle && h.vals[i] > best) {
			best = h.vals[i];
		}
	}
	for (int i = 0; i < h.count; i++) {
		if (best != 0 && h.r[i].value_handle == best) {
			return &h.r[i];
		}
	}
	return NULL;
}

static uint8_t descs_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			struct bt_gatt_discover_params *params)
{
	if (attr == NULL) {
		next(ST_REFS);
		return BT_GATT_ITER_STOP;
	}
	struct report *r = owner_of(attr->handle);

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
	if (err) {
		fail("reading a report reference", err);
		return BT_GATT_ITER_STOP;
	}
	if (data != NULL) {
		if (length >= 2) {
			const uint8_t *d = data;

			h.r[h.ref_i].id = d[0];
			h.r[h.ref_i].type = d[1];
		}
		return BT_GATT_ITER_CONTINUE;
	}
	h.ref_i++;
	next(ST_REFS);
	return BT_GATT_ITER_STOP;
}

static uint8_t map_read_cb(struct bt_conn *conn, uint8_t err, struct bt_gatt_read_params *params,
			   const void *data, uint16_t length)
{
	if (err) {
		fail("reading the report map", err);
		return BT_GATT_ITER_STOP;
	}
	if (data != NULL) {
		uint16_t room = sizeof(h.map) - h.map_len;
		uint16_t n = MIN(room, length);

		memcpy(&h.map[h.map_len], data, n);
		h.map_len += n;
		if (n < length) {
			h.map_truncated = true;
			return BT_GATT_ITER_STOP; /* no NULL call follows a STOP */
		}
		return BT_GATT_ITER_CONTINUE;
	}
	next(ST_SUBSCRIBE);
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

	cal_keys_report(r->id, data, length);
	return BT_GATT_ITER_CONTINUE;
}

/* --- the steps ----------------------------------------------------------------------------- */

static void step_fn(struct k_work *work)
{
	struct bt_conn *conn = h.conn;
	int err = 0;

	if (conn == NULL) {
		return;
	}
	if (h.failed) {
		h.step = ST_IDLE;
		cal_link_setup_done(conn, false);
		return;
	}

	switch (h.step) {
	case ST_SERVICE:
		disc = (struct bt_gatt_discover_params){
			.uuid = BT_UUID_HIDS,
			.func = service_cb,
			.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE,
			.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE,
			.type = BT_GATT_DISCOVER_PRIMARY,
		};
		err = bt_gatt_discover(conn, &disc);
		break;

	case ST_CHARS:
		disc = (struct bt_gatt_discover_params){
			.uuid = NULL,
			.func = chars_cb,
			.start_handle = h.start + 1,
			.end_handle = h.end,
			.type = BT_GATT_DISCOVER_CHARACTERISTIC,
		};
		err = bt_gatt_discover(conn, &disc);
		break;

	case ST_DESCS:
		if (h.count == 0) {
			fail("finding HID reports", -ENOENT);
			return;
		}
		disc = (struct bt_gatt_discover_params){
			.uuid = NULL,
			.func = descs_cb,
			.start_handle = h.start + 1,
			.end_handle = h.end,
			.type = BT_GATT_DISCOVER_DESCRIPTOR,
		};
		err = bt_gatt_discover(conn, &disc);
		break;

	case ST_REFS:
		while (h.ref_i < h.count && h.r[h.ref_i].ref_handle == 0) {
			h.ref_i++; /* no reference: id 0, type unknown */
		}
		if (h.ref_i >= h.count) {
			next(ST_MAP);
			return;
		}
		rd = (struct bt_gatt_read_params){
			.func = ref_read_cb,
			.handle_count = 1,
			.single = {.handle = h.r[h.ref_i].ref_handle, .offset = 0},
		};
		err = bt_gatt_read(conn, &rd);
		break;

	case ST_MAP:
		if (h.map_handle == 0) {
			LOG_WRN("caliper: no report map, assuming a standard keyboard report");
			next(ST_SUBSCRIBE);
			return;
		}
		h.map_len = 0;
		rd = (struct bt_gatt_read_params){
			.func = map_read_cb,
			.handle_count = 1,
			.single = {.handle = h.map_handle, .offset = 0},
		};
		err = bt_gatt_read(conn, &rd);
		break;

	case ST_SUBSCRIBE: {
		int keyboards;

		if (h.map_truncated) {
			LOG_WRN("caliper: report map larger than CAL_REPORT_MAP_SIZE (caliper_config.h), "
				"reading only the start");
		}
		LOG_HEXDUMP_DBG(h.map, h.map_len, "caliper: report map");
		keyboards = cal_keys_parse_map(h.map, h.map_len);
		LOG_INF("caliper: %d report(s), %d keyboard layout(s) in the report map", h.count,
			keyboards);

		int subscribed = 0;

		for (int i = 0; i < h.count; i++) {
			struct report *r = &h.r[i];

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
				LOG_WRN("caliper: subscribe to report id %d failed (%d)", r->id, e);
				continue;
			}
			LOG_DBG("caliper: subscribed to report id %d (handle 0x%04x)", r->id,
				r->value_handle);
			subscribed++;
		}
		h.step = ST_DONE;
		cal_link_setup_done(conn, subscribed > 0);
		return;
	}

	default:
		return;
	}

	if (err) {
		fail("a GATT request", err);
	}
}

/* --- entry points -------------------------------------------------------------------------- */

void cal_hogp_start(struct bt_conn *conn)
{
	if (h.conn == conn && h.step != ST_IDLE) {
		return; /* already running (encryption changed again) */
	}
	cal_hogp_reset();
	h.conn = conn;
	LOG_INF("caliper: reading its HID description");
	next(ST_SERVICE);
}

void cal_hogp_reset(void)
{
	static struct k_work_sync sync;

	/* called from Bluetooth callbacks, never from the work queue itself */
	k_work_cancel_sync(&step_work, &sync);
	memset(&h, 0, sizeof(h));
	cal_keys_layout_reset();
}
