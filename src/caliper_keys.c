/*
 * korz-caliper: turns the device's HID input reports into ZMK key presses.
 * The report map (HID descriptor) says where the keys are inside each report: a modifier
 * bitmap, a key array (boot keyboards) and/or a key bitmap (NKRO). Changes between two reports
 * become presses and releases; each key goes through the CAL_REMAP table and is raised as a
 * normal ZMK keycode event, so the keyboard's own listeners (HID, caps word, lights) see it.
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <string.h>

#include <zmk/hid.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>

#include "caliper_internal.h"
#include "caliper_config_load.h"

LOG_MODULE_DECLARE(korz_caliper, CONFIG_KORZ_CALIPER_LOG_LEVEL);

/* ---------------------------------------------------------------------------------------------
 * Report layouts
 * ------------------------------------------------------------------------------------------- */

#define MAX_LAYOUTS 8
#define MAX_FIELDS  3
#define MAX_KEYS    16 /* keys held at once that are tracked */

struct field {
	uint16_t bit_off;
	uint8_t count;
	uint8_t size;   /* bits per entry: 1 for bitmaps */
	uint8_t min;    /* first usage */
	bool bitmap;    /* true: one bit per usage; false: array of usage numbers */
	int32_t lmin;   /* array: logical minimum */
};

struct layout {
	bool used;
	uint8_t id;
	uint16_t bits; /* running input size while parsing */
	uint8_t nfields;
	struct field f[MAX_FIELDS];
};

/* written by the HID setup (system work queue), read by report processing (same queue) */
static struct layout layouts[MAX_LAYOUTS];

void cal_keys_layout_reset(void)
{
	memset(layouts, 0, sizeof(layouts));
}

static struct layout *layout_for(uint8_t id, bool create)
{
	for (int i = 0; i < MAX_LAYOUTS; i++) {
		if (layouts[i].used && layouts[i].id == id) {
			return &layouts[i];
		}
	}
	if (!create) {
		return NULL;
	}
	for (int i = 0; i < MAX_LAYOUTS; i++) {
		if (!layouts[i].used) {
			layouts[i].used = true;
			layouts[i].id = id;
			return &layouts[i];
		}
	}
	return NULL;
}

static void add_field(struct layout *l, struct field f)
{
	if (l != NULL && l->nfields < MAX_FIELDS) {
		l->f[l->nfields++] = f;
	}
}

/* Minimal HID report descriptor walk. Only what keyboards use is understood; everything else
 * just moves the bit position on. Returns the number of report ids with keyboard keys. */
int cal_keys_parse_map(const uint8_t *d, uint16_t len)
{
	struct globals {
		uint32_t page;
		uint32_t size;
		uint32_t count;
		int32_t lmin;
	} g = {0}, stack[2];
	int sp = 0;
	uint8_t rid = 0;
	uint32_t umin = 0;
	bool has_umin = false;
	uint32_t first_usage = 0;
	bool has_usage = false;
	struct layout *cur; /* layouts also track the running bit offset of non-keyboard ids */

	cal_keys_layout_reset();
	cur = layout_for(0, true);

	for (uint16_t i = 0; i < len;) {
		uint8_t b = d[i++];

		if (b == 0xFE) { /* long item: skip */
			if (i + 1 >= len) {
				break;
			}
			i += 2 + d[i];
			continue;
		}
		uint8_t sz = b & 0x03;

		if (sz == 3) {
			sz = 4;
		}
		if (i + sz > len) {
			break;
		}
		uint32_t v = 0;

		for (int k = 0; k < sz; k++) {
			v |= (uint32_t)d[i + k] << (8 * k);
		}
		int32_t sv = sz == 1 ? (int8_t)v : sz == 2 ? (int16_t)v : (int32_t)v;

		i += sz;

		switch (b & 0xFC) {
		/* global items */
		case 0x04: g.page = v; break;
		case 0x14: g.lmin = sv; break;
		case 0x74: g.size = v; break;
		case 0x94: g.count = v; break;
		case 0x84:
			rid = v;
			cur = layout_for(rid, true);
			break;
		case 0xA4:
			if (sp < (int)ARRAY_SIZE(stack)) {
				stack[sp++] = g;
			}
			break;
		case 0xB4:
			if (sp > 0) {
				g = stack[--sp];
			}
			break;
		/* local items */
		case 0x08:
			if (!has_usage) {
				first_usage = v;
				has_usage = true;
			}
			break;
		case 0x18:
			umin = v;
			has_umin = true;
			break;
		/* main items */
		case 0x80: { /* Input */
			uint32_t page = g.page;
			uint32_t first = has_umin ? umin : (has_usage ? first_usage : 0);

			if (sz == 4 && has_usage && (first_usage >> 16)) { /* extended usage */
				page = first_usage >> 16;
			}
			bool constant = v & 0x01;
			bool variable = v & 0x02;

			if (cur != NULL && !constant && page == HID_USAGE_KEY && g.count > 0) {
				struct field f = {
					.bit_off = cur->bits,
					.count = MIN(g.count, 255),
					.size = g.size,
					.min = first & 0xFF,
					.bitmap = variable && g.size == 1,
					.lmin = g.lmin,
				};

				if (f.bitmap || (!variable && g.size >= 1 && g.size <= 16)) {
					add_field(cur, f);
				}
			}
			if (cur != NULL) {
				cur->bits += g.size * g.count;
			}
		}
			__fallthrough;
		case 0x90: /* Output */
		case 0xB0: /* Feature */
		case 0xA0: /* Collection */
		case 0xC0: /* End collection */
			has_umin = false;
			has_usage = false;
			break;
		default:
			break;
		}
	}

	int n = 0;

	for (int i = 0; i < MAX_LAYOUTS; i++) {
		if (layouts[i].used && layouts[i].nfields == 0) {
			layouts[i].used = false; /* not a keyboard report */
		}
		if (layouts[i].used) {
			n++;
			LOG_INF("caliper: keyboard report id %d, %d field(s)", layouts[i].id,
				layouts[i].nfields);
		}
	}
	return n;
}

/* the layout of a boot keyboard report: modifiers, reserved byte, 6 keys */
static const struct layout boot_layout = {
	.used = true,
	.nfields = 2,
	.f = {
		{.bit_off = 0, .count = 8, .size = 1, .min = 0xE0, .bitmap = true},
		{.bit_off = 16, .count = 6, .size = 8, .min = 0, .bitmap = false},
	},
};

static uint32_t get_bits(const uint8_t *d, uint16_t len, uint32_t off, uint8_t size)
{
	uint32_t v = 0;

	for (uint8_t k = 0; k < size; k++) {
		uint32_t bit = off + k;

		if (bit / 8 >= len) {
			break;
		}
		if (d[bit / 8] & BIT(bit % 8)) {
			v |= BIT(k);
		}
	}
	return v;
}

/* ---------------------------------------------------------------------------------------------
 * Key changes
 * ------------------------------------------------------------------------------------------- */

struct remap_entry {
	uint32_t from;
	uint32_t to;
};

static const struct remap_entry remap[] = {CAL_REMAP};

/* keypad -> normal keys, applied first when CAL_KEYPAD_TO_DIGITS is 1 */
static uint8_t keypad_to_digit(uint8_t u)
{
	if (u >= HID_USAGE_KEY_KEYPAD_1_AND_END && u <= HID_USAGE_KEY_KEYPAD_9_AND_PAGEUP) {
		return HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION + (u - HID_USAGE_KEY_KEYPAD_1_AND_END);
	}
	switch (u) {
	case HID_USAGE_KEY_KEYPAD_0_AND_INSERT:
		return HID_USAGE_KEY_KEYBOARD_0_AND_RIGHT_PARENTHESIS;
	case HID_USAGE_KEY_KEYPAD_PERIOD_AND_DELETE:
		return HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN;
	case HID_USAGE_KEY_KEYPAD_MINUS:
		return HID_USAGE_KEY_KEYBOARD_MINUS_AND_UNDERSCORE;
	case HID_USAGE_KEY_KEYPAD_ENTER:
		return HID_USAGE_KEY_KEYBOARD_RETURN_ENTER;
	default:
		return u;
	}
}

/* Usage from the device -> encoded ZMK key to send (0 = nothing). */
static uint32_t map_usage(uint8_t u)
{
	if (CAL_KEYPAD_TO_DIGITS) {
		u = keypad_to_digit(u);
	}
	for (int i = 0; i < (int)ARRAY_SIZE(remap); i++) {
		uint16_t page = ZMK_HID_USAGE_PAGE(remap[i].from);

		if ((page == 0 || page == HID_USAGE_KEY) &&
		    ZMK_HID_USAGE_ID(remap[i].from) == u) {
			return remap[i].to;
		}
	}
	return ZMK_HID_USAGE(HID_USAGE_KEY, u);
}

/* ---------------------------------------------------------------------------------------------
 * Report processing (system work queue)
 * ------------------------------------------------------------------------------------------- */

struct cal_report {
	uint8_t id;
	uint8_t len;
	uint8_t data[30];
};

K_MSGQ_DEFINE(cal_report_q, sizeof(struct cal_report), 16, 4);

static uint8_t held[MAX_KEYS];
static bool held_typed[MAX_KEYS]; /* false: taken by the reading handler, not typed */
static uint8_t nheld;
static atomic_t release_all_req;

/* ---- readings for another module ---- */

static korz_caliper_reading_handler_t reading_handler;
static char reading[24];
static uint8_t reading_len;

void korz_caliper_set_reading_handler(korz_caliper_reading_handler_t handler)
{
	reading_handler = handler;
	reading_len = 0;
}

/* one key of a reading (raw usage from the device); true when the reading is complete */
static void reading_key(uint8_t u)
{
	u = keypad_to_digit(u);

	char c = 0;

	if (u >= HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION &&
	    u <= HID_USAGE_KEY_KEYBOARD_9_AND_LEFT_PARENTHESIS) {
		c = '1' + (u - HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION);
	} else if (u == HID_USAGE_KEY_KEYBOARD_0_AND_RIGHT_PARENTHESIS) {
		c = '0';
	} else if (u == HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN ||
		   u == HID_USAGE_KEY_KEYBOARD_COMMA_AND_LESS_THAN) {
		c = '.';
	} else if (u == HID_USAGE_KEY_KEYBOARD_MINUS_AND_UNDERSCORE) {
		c = '-';
	} else if (u == HID_USAGE_KEY_KEYBOARD_RETURN_ENTER || u == HID_USAGE_KEY_KEYBOARD_TAB) {
		if (reading_len > 0 && reading_handler != NULL) {
			reading[reading_len] = '\0';
			LOG_INF("caliper: reading '%s' to the handler", reading);
			reading_handler(reading);
		}
		reading_len = 0;
		return;
	}
	if (c != 0 && reading_len < sizeof(reading) - 1) {
		reading[reading_len++] = c;
	}
}

static void send(uint8_t usage, bool pressed)
{
	uint32_t enc = map_usage(usage);

	if (enc == CAL_DROP) {
		return;
	}
	raise_zmk_keycode_state_changed_from_encoded(enc, pressed, k_uptime_get());
}

static void release_all(void)
{
	for (int i = 0; i < nheld; i++) {
		if (held_typed[i]) {
			send(held[i], false);
		}
	}
	nheld = 0;
	reading_len = 0;
}

static bool in_set(const uint8_t *set, int n, uint8_t u)
{
	for (int i = 0; i < n; i++) {
		if (set[i] == u) {
			return true;
		}
	}
	return false;
}

static void process(const struct cal_report *rep)
{
	const struct layout *l = layout_for(rep->id, false);

	if (l == NULL) {
		if (rep->len != 8) {
			LOG_DBG("caliper: report id %d (%d bytes) ignored", rep->id, rep->len);
			return;
		}
		l = &boot_layout; /* no usable report map: assume the standard keyboard report */
	}

	uint8_t now[MAX_KEYS];
	int n = 0;

	for (int fi = 0; fi < l->nfields; fi++) {
		const struct field *f = &l->f[fi];

		for (int k = 0; k < f->count; k++) {
			uint32_t usage;

			if (f->bitmap) {
				if (!get_bits(rep->data, rep->len, f->bit_off + k, 1)) {
					continue;
				}
				usage = f->min + k;
			} else {
				uint32_t val = get_bits(rep->data, rep->len, f->bit_off + k * f->size,
							f->size);

				if (val == 0) {
					continue;
				}
				usage = f->min + (val - f->lmin);
				if (usage == 0x01 /* ErrorRollOver */) {
					return; /* too many keys: keep the current state */
				}
			}
			if (usage > 0xFF || usage < HID_USAGE_KEY_KEYBOARD_A) {
				continue;
			}
			if (n < MAX_KEYS && !in_set(now, n, usage)) {
				now[n++] = usage;
			}
		}
	}

	/* releases first, then presses, in report order */
	for (int i = 0; i < nheld;) {
		if (!in_set(now, n, held[i])) {
			if (held_typed[i]) {
				send(held[i], false);
			}
			nheld--;
			held[i] = held[nheld];
			held_typed[i] = held_typed[nheld];
		} else {
			i++;
		}
	}
	for (int i = 0; i < n; i++) {
		if (!in_set(held, nheld, now[i]) && nheld < MAX_KEYS) {
			/* decided at press time, so a key is released the way it was pressed */
			bool typed = reading_handler == NULL;

			held[nheld] = now[i];
			held_typed[nheld] = typed;
			nheld++;
			if (typed) {
				send(now[i], true);
			} else {
				reading_key(now[i]);
			}
		}
	}
}

static void report_work_fn(struct k_work *work)
{
	struct cal_report rep;

	if (atomic_clear(&release_all_req)) {
		k_msgq_purge(&cal_report_q);
		release_all();
		return;
	}
	while (k_msgq_get(&cal_report_q, &rep, K_NO_WAIT) == 0) {
		process(&rep);
	}
}

static K_WORK_DEFINE(report_work, report_work_fn);

void cal_keys_report(uint8_t report_id, const uint8_t *data, uint16_t len)
{
	struct cal_report rep = {.id = report_id, .len = MIN(len, sizeof(rep.data))};

	memcpy(rep.data, data, rep.len);
	if (k_msgq_put(&cal_report_q, &rep, K_NO_WAIT) != 0) {
		LOG_WRN("caliper: report queue full, report dropped");
	}
	k_work_submit(&report_work);
}

void cal_keys_release_all(void)
{
	atomic_set(&release_all_req, 1);
	k_work_submit(&report_work);
}
