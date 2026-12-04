/* korz-caliper: reads config/caliper_config.h from the ZMK config folder, then fills defaults */
#pragma once

#include <dt-bindings/zmk/keys.h>

#define CAL_DROP 0

#if __has_include("caliper_config.h")
#include "caliper_config.h"
#endif

#ifndef CAL_NAME_PREFIX
#define CAL_NAME_PREFIX ""
#endif
#ifndef CAL_PAIR_MIN_RSSI
#define CAL_PAIR_MIN_RSSI -70
#endif
#ifndef CAL_SCAN_INTERVAL_MS
#define CAL_SCAN_INTERVAL_MS 320
#endif
#ifndef CAL_SCAN_WINDOW_MS
#define CAL_SCAN_WINDOW_MS 30
#endif
#ifndef CAL_START_DELAY_MS
#define CAL_START_DELAY_MS 2000
#endif
#ifndef CAL_KEYPAD_TO_DIGITS
#define CAL_KEYPAD_TO_DIGITS 1
#endif
#ifndef CAL_REMAP
#define CAL_REMAP {ENTER, TAB}, {SPACE, CAL_DROP}
#endif

#if CAL_SCAN_WINDOW_MS > CAL_SCAN_INTERVAL_MS
#error "caliper_config.h: CAL_SCAN_WINDOW_MS must not be larger than CAL_SCAN_INTERVAL_MS"
#endif
