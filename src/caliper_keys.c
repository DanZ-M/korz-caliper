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
static struct layout layouts_all[CAL_SLOTS][MAX_LAYOUTS];

void cal_keys_layout_reset(uint8_t slot)
{
	memset(layouts_all[slot], 0, sizeof(layouts_all[slot]));
}

static struct layout *layout_for(uint8_t slot, uint8_t id, bool create)
{
	struct layout *layouts = layouts_all[slot];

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
int cal_keys_parse_map(uint8_t slot, const uint8_t *d, uint16_t len)
{
	struct layout *layouts = layouts_all[slot];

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

	cal_keys_layout_reset(slot);
	cur = layout_for(slot, 0, true);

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
			cur = layout_for(slot, rid, true);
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
			LOG_INF("%s: keyboard report id %d, %d field(s)", korz_caliper_slot_name(slot),
				layouts[i].id,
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
static const bool slot_keyfix[] = {CAL_SLOT_0_KEYFIX, CAL_SLOT_1_KEYFIX, CAL_SLOT_2_KEYFIX,
				   CAL_SLOT_3_KEYFIX};

static uint32_t map_usage(uint8_t slot, uint8_t u)
{
	if (!slot_keyfix[slot]) {
		return ZMK_HID_USAGE(HID_USAGE_KEY, u); /* this device's keys go through unchanged */
	}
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
	uint8_t slot;
	uint8_t id;
	uint8_t len;
	uint8_t data[30];
};

K_MSGQ_DEFINE(cal_report_q, sizeof(struct cal_report), 16, 4);

/* what is held down, per device slot */
struct held_state {
	uint8_t held[MAX_KEYS];
	bool typed[MAX_KEYS]; /* false: taken by the reading handler, not typed */
	uint8_t n;
	char reading[24];
	uint8_t reading_len;
};

static struct held_state hs[CAL_SLOTS];
static atomic_t release_all_req; /* bit per slot */

/* slots whose keys become readings when a handler is set (CAL_SLOT_n_READING) */
static const bool slot_reading[] = {CAL_SLOT_0_READING, CAL_SLOT_1_READING, CAL_SLOT_2_READING,
				    CAL_SLOT_3_READING};

/* ---- readings for another module ---- */

static korz_caliper_reading_handler_t reading_handler;

void korz_caliper_set_reading_handler(korz_caliper_reading_handler_t handler)
{
	reading_handler = handler;
	for (int i = 0; i < CAL_SLOTS; i++) {
		hs[i].reading_len = 0;
	}
}

/* one key of a reading (raw usage from the device) */
static void reading_key(uint8_t slot, uint8_t u)
{
	struct held_state *st = &hs[slot];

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
		if (st->reading_len > 0 && reading_handler != NULL) {
			st->reading[st->reading_len] = '\0';
			LOG_INF("%s: reading '%s' to the handler", korz_caliper_slot_name(slot),
				st->reading);
			reading_handler(st->reading);
		}
		st->reading_len = 0;
		return;
	}
	if (c != 0 && st->reading_len < sizeof(st->reading) - 1) {
		st->reading[st->reading_len++] = c;
	}
}

static void send(uint8_t slot, uint8_t usage, bool pressed)
{
	if (cal_vkey_send(slot, 0, usage, pressed)) {
		return; /* the keymap has this key (config/devices/slotN.h) */
	}
	uint32_t enc = map_usage(slot, usage);

	if (enc == CAL_DROP) {
		return;
	}
	raise_zmk_keycode_state_changed_from_encoded(enc, pressed, k_uptime_get());
}

/* consumer controls (volume, play, ...) held, per slot: the usage, 0 = none */
static uint16_t cons_held[CAL_SLOTS];

static void release_all(uint8_t slot)
{
	struct held_state *st = &hs[slot];

	if (cons_held[slot]) {
		cal_vkey_send(slot, 1, cons_held[slot], false);
		cons_held[slot] = 0;
	}

	for (int i = 0; i < st->n; i++) {
		if (st->typed[i]) {
			send(slot, st->held[i], false);
		}
	}
	st->n = 0;
	st->reading_len = 0;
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
	struct held_state *st = &hs[rep->slot];
	const struct layout *l = layout_for(rep->slot, rep->id, false);

	if (l == NULL) {
		if (rep->len == 2 && cal_vkey_has_page(rep->slot, 1)) {
			/* a consumer report: one 16-bit usage (volume up, mute, ...), 0 = released */
			uint16_t u = rep->data[0] | (rep->data[1] << 8);

			if (u != cons_held[rep->slot]) {
				if (cons_held[rep->slot]) {
					cal_vkey_send(rep->slot, 1, cons_held[rep->slot], false);
				}
				if (u) {
					cal_vkey_send(rep->slot, 1, u, true);
				}
				cons_held[rep->slot] = u;
			}
			return;
		}
		if (rep->len != 8) {
			/* the first few of each kind show what this device sends (for the tables) */
			static uint8_t shown;

			if (shown < 12) {
				shown++;
				LOG_INF("%s: report id %d, %d bytes, not a keyboard report: %02x %02x %02x %02x",
					korz_caliper_slot_name(rep->slot), rep->id, rep->len, rep->data[0],
					rep->len > 1 ? rep->data[1] : 0, rep->len > 2 ? rep->data[2] : 0,
					rep->len > 3 ? rep->data[3] : 0);
			}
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
	for (int i = 0; i < st->n;) {
		if (!in_set(now, n, st->held[i])) {
			if (st->typed[i]) {
				send(rep->slot, st->held[i], false);
			}
			st->n--;
			st->held[i] = st->held[st->n];
			st->typed[i] = st->typed[st->n];
		} else {
			i++;
		}
	}
	for (int i = 0; i < n; i++) {
		if (!in_set(st->held, st->n, now[i]) && st->n < MAX_KEYS) {
			/* decided at press time, so a key is released the way it was pressed */
			bool typed = reading_handler == NULL || !slot_reading[rep->slot];

			st->held[st->n] = now[i];
			st->typed[st->n] = typed;
			st->n++;
			if (typed) {
				send(rep->slot, now[i], true);
			} else {
				reading_key(rep->slot, now[i]);
			}
		}
	}
}

static void report_work_fn(struct k_work *work)
{
	struct cal_report rep;

	atomic_val_t rel = atomic_clear(&release_all_req);

	if (rel) {
		k_msgq_purge(&cal_report_q);
		for (int i = 0; i < CAL_SLOTS; i++) {
			if (rel & BIT(i)) {
				release_all(i);
			}
		}
		return;
	}
	while (k_msgq_get(&cal_report_q, &rep, K_NO_WAIT) == 0) {
		process(&rep);
	}
}

static K_WORK_DEFINE(report_work, report_work_fn);

void cal_keys_report(uint8_t slot, uint8_t report_id, const uint8_t *data, uint16_t len)
{
	struct cal_report rep = {.slot = slot, .id = report_id, .len = MIN(len, sizeof(rep.data))};

	memcpy(rep.data, data, rep.len);
	if (k_msgq_put(&cal_report_q, &rep, K_NO_WAIT) != 0) {
		LOG_WRN("%s: report queue full, report dropped", korz_caliper_slot_name(slot));
	}
	k_work_submit(&report_work);
}

void cal_keys_release_all(uint8_t slot)
{
	atomic_or(&release_all_req, BIT(slot));
	k_work_submit(&report_work);
}
