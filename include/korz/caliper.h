/* korz-caliper public interface, for other modules (lights, displays) */
#pragma once

#include <stdbool.h>

enum korz_caliper_state {
	KORZ_CALIPER_OFF,       /* bridge switched off (&cal CAL_ONOFF) */
	KORZ_CALIPER_SEARCHING, /* waiting for the device to advertise */
	KORZ_CALIPER_SETUP,     /* connected, pairing / reading its HID description */
	KORZ_CALIPER_READY,     /* readings arrive */
};

enum korz_caliper_state korz_caliper_state(void);
bool korz_caliper_is_paired(void);

/* Forget the paired device; the next one that advertises and matches the filter is taken. */
void korz_caliper_forget(void);
/* Switch the bridge on/off (off = disconnect, stop looking). Not saved: on after a restart. */
void korz_caliper_set_enabled(bool on);
bool korz_caliper_is_enabled(void);
