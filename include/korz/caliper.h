/* korz-caliper public interface, for other modules (lights, displays) */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <zmk/event_manager.h>

enum korz_caliper_state {
	KORZ_CALIPER_OFF,       /* bridge switched off (&cal CAL_ONOFF) */
	KORZ_CALIPER_SEARCHING, /* waiting for the device to advertise */
	KORZ_CALIPER_SETUP,     /* connected, pairing / reading its HID description */
	KORZ_CALIPER_READY,     /* readings arrive */
	KORZ_CALIPER_RESTING,   /* not connected and not searching (search window closed) */
	KORZ_CALIPER_HUNTING,   /* not connected, searching harder (korz_caliper_hunt) */
};

/* Raised (on the system work queue) when korz_caliper_state() or korz_caliper_is_enabled() changes:
 * for displays and lights, which then read the state functions below. */
struct korz_caliper_changed {
	enum korz_caliper_state state;
	bool enabled;
	uint8_t slot; /* which device slot changed; the functions without "slot" below are slot 0 */
};

ZMK_EVENT_DECLARE(korz_caliper_changed);

enum korz_caliper_state korz_caliper_state(void);
bool korz_caliper_is_paired(void);

/* Open a search window (CAL_SEARCH_MINUTES) for the caliper; restarts it if one is open. */
void korz_caliper_search(void);
/* Search harder for `seconds`, also when the search window is closed; 0 ends a hunt now. */
void korz_caliper_hunt(uint32_t seconds);
/* Close the search window now: stop looking. A connected caliper stays connected. */
void korz_caliper_rest(void);

/* Forget the paired device; the next one that advertises and matches the filter is taken. */
void korz_caliper_forget(void);
/* Switch the bridge on/off (off = disconnect, stop looking). Not saved: on after a restart. */
void korz_caliper_set_enabled(bool on);
bool korz_caliper_is_enabled(void);

/*
 * Readings for another module (e.g. a calculator). With a handler set, the device's keys are not
 * typed: the characters of one reading (digits, '.', '-') are collected and the handler gets the
 * text when the device ends the reading (Enter or Tab). NULL = type as usual. The handler runs
 * on the system work queue.
 */
typedef void (*korz_caliper_reading_handler_t)(const char *text);
void korz_caliper_set_reading_handler(korz_caliper_reading_handler_t handler);

/*
 * Device slots: the same, for any slot (0 .. korz_caliper_slot_count() - 1). The functions above
 * are slot 0, the caliper. Each slot has its own bond, name and search window.
 */
uint8_t korz_caliper_slot_count(void);
const char *korz_caliper_slot_name(uint8_t slot); /* CAL_SLOT_n_NAME */
enum korz_caliper_state korz_caliper_slot_state(uint8_t slot);
bool korz_caliper_slot_is_paired(uint8_t slot);
bool korz_caliper_slot_is_enabled(uint8_t slot);
/* "always": a paired device is looked for all the time, not only in a search window. Saved in the dongle
 * (CAL_SLOT_n_ALWAYS is the start value). Does nothing for a slot without a paired device. */
bool korz_caliper_slot_is_always(uint8_t slot);
void korz_caliper_slot_set_always(uint8_t slot, bool on);
void korz_caliper_slot_set_enabled(uint8_t slot, bool on);
void korz_caliper_slot_search(uint8_t slot);
void korz_caliper_slot_hunt(uint8_t slot, uint32_t seconds);
void korz_caliper_slot_rest(uint8_t slot);
void korz_caliper_slot_forget(uint8_t slot);
