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
#ifndef CAL_SLOTS
#define CAL_SLOTS 3
#endif
#ifndef CAL_SLOT_0_NAME
#define CAL_SLOT_0_NAME "CALIPER"
#endif
#ifndef CAL_SLOT_0_PREFIX
#define CAL_SLOT_0_PREFIX CAL_NAME_PREFIX
#endif
#ifndef CAL_SLOT_0_KEYFIX
#define CAL_SLOT_0_KEYFIX 1
#endif
#ifndef CAL_SLOT_0_READING
#define CAL_SLOT_0_READING 1
#endif
#ifndef CAL_SLOT_0_ALWAYS
#define CAL_SLOT_0_ALWAYS 0
#endif
#ifndef CAL_SLOT_1_NAME
#define CAL_SLOT_1_NAME "NUMPAD"
#endif
#ifndef CAL_SLOT_1_PREFIX
#define CAL_SLOT_1_PREFIX ""
#endif
#ifndef CAL_SLOT_1_KEYFIX
#define CAL_SLOT_1_KEYFIX 0
#endif
#ifndef CAL_SLOT_1_READING
#define CAL_SLOT_1_READING 0
#endif
#ifndef CAL_SLOT_1_ALWAYS
#define CAL_SLOT_1_ALWAYS 0
#endif
#ifndef CAL_SLOT_2_NAME
#define CAL_SLOT_2_NAME "DEVICE 3"
#endif
#ifndef CAL_SLOT_2_PREFIX
#define CAL_SLOT_2_PREFIX ""
#endif
#ifndef CAL_SLOT_2_KEYFIX
#define CAL_SLOT_2_KEYFIX 0
#endif
#ifndef CAL_SLOT_2_READING
#define CAL_SLOT_2_READING 0
#endif
#ifndef CAL_SLOT_2_ALWAYS
#define CAL_SLOT_2_ALWAYS 0
#endif
#ifndef CAL_SLOT_3_NAME
#define CAL_SLOT_3_NAME "DEVICE 4"
#endif
#ifndef CAL_SLOT_3_PREFIX
#define CAL_SLOT_3_PREFIX ""
#endif
#ifndef CAL_SLOT_3_KEYFIX
#define CAL_SLOT_3_KEYFIX 0
#endif
#ifndef CAL_SLOT_3_READING
#define CAL_SLOT_3_READING 0
#endif
#ifndef CAL_SLOT_3_ALWAYS
#define CAL_SLOT_3_ALWAYS 0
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
#ifndef CAL_SEARCH_MINUTES
#define CAL_SEARCH_MINUTES 5
#endif
#ifndef CAL_SEARCH_AT_BOOT
#define CAL_SEARCH_AT_BOOT 1
#endif
#ifndef CAL_HUNT_SCAN_INTERVAL_MS
#define CAL_HUNT_SCAN_INTERVAL_MS 60
#endif
#ifndef CAL_CONN_INTERVAL_MIN_MS
#define CAL_CONN_INTERVAL_MIN_MS 15
#endif
#ifndef CAL_CONN_INTERVAL_MAX_MS
#define CAL_CONN_INTERVAL_MAX_MS 30
#endif
#ifndef CAL_CONN_LATENCY
#define CAL_CONN_LATENCY 10
#endif
#ifndef CAL_CONN_TIMEOUT_MS
#define CAL_CONN_TIMEOUT_MS 2000
#endif
#ifndef CAL_SLOT_0_CONNFIX
#define CAL_SLOT_0_CONNFIX 0
#endif
#ifndef CAL_SLOT_1_CONNFIX
#define CAL_SLOT_1_CONNFIX 1
#endif
#ifndef CAL_SLOT_2_CONNFIX
#define CAL_SLOT_2_CONNFIX 0
#endif
#ifndef CAL_SLOT_3_CONNFIX
#define CAL_SLOT_3_CONNFIX 0
#endif
/* the number of keys of the physical layout: the virtual key positions of the devices start after them */
#ifndef CAL_VPOS_BASE
#define CAL_VPOS_BASE 42
#endif
#ifndef CAL_HUNT_SCAN_WINDOW_MS
#define CAL_HUNT_SCAN_WINDOW_MS 50
#endif
#ifndef CAL_MAX_REPORTS
#define CAL_MAX_REPORTS 8
#endif
#ifndef CAL_REPORT_MAP_SIZE
#define CAL_REPORT_MAP_SIZE 512
#endif
#ifndef CAL_KEYPAD_TO_DIGITS
#define CAL_KEYPAD_TO_DIGITS 1
#endif
#ifndef CAL_REMAP
#define CAL_REMAP {ENTER, TAB}, {SPACE, CAL_DROP}
#endif

#if CAL_SEARCH_MINUTES < 0 || CAL_SEARCH_MINUTES > 1440
#error "caliper_config.h: CAL_SEARCH_MINUTES must be 0..1440"
#endif
#if CAL_SEARCH_AT_BOOT < 0 || CAL_SEARCH_AT_BOOT > 1
#error "caliper_config.h: CAL_SEARCH_AT_BOOT must be 0 or 1"
#endif
#if CAL_HUNT_SCAN_INTERVAL_MS < 3 || CAL_HUNT_SCAN_INTERVAL_MS > 10240
#error "caliper_config.h: CAL_HUNT_SCAN_INTERVAL_MS must be 3..10240"
#endif
#if CAL_HUNT_SCAN_WINDOW_MS < 3 || CAL_HUNT_SCAN_WINDOW_MS > CAL_HUNT_SCAN_INTERVAL_MS
#error "caliper_config.h: CAL_HUNT_SCAN_WINDOW_MS must be 3..CAL_HUNT_SCAN_INTERVAL_MS"
#endif
#if CAL_SLOTS < 1 || CAL_SLOTS > 4
#error "caliper_config.h: CAL_SLOTS must be 1..4"
#endif
#if CAL_SLOT_0_READING < 0 || CAL_SLOT_0_READING > 1 || CAL_SLOT_1_READING < 0 || \
	CAL_SLOT_1_READING > 1 || CAL_SLOT_2_READING < 0 || CAL_SLOT_2_READING > 1 || \
	CAL_SLOT_3_READING < 0 || CAL_SLOT_3_READING > 1
#error "caliper_config.h: CAL_SLOT_n_READING must be 0 or 1"
#endif
#if CAL_CONN_INTERVAL_MIN_MS < 8 || CAL_CONN_INTERVAL_MAX_MS < CAL_CONN_INTERVAL_MIN_MS || \
	CAL_CONN_INTERVAL_MAX_MS > 4000
#error "caliper_config.h: CAL_CONN_INTERVAL_MIN_MS must be 8..CAL_CONN_INTERVAL_MAX_MS, MAX up to 4000"
#endif
#if CAL_CONN_LATENCY < 0 || CAL_CONN_LATENCY > 499
#error "caliper_config.h: CAL_CONN_LATENCY must be 0..499"
#endif
#if CAL_CONN_TIMEOUT_MS < 100 || CAL_CONN_TIMEOUT_MS > 32000
#error "caliper_config.h: CAL_CONN_TIMEOUT_MS must be 100..32000"
#endif
#if CAL_CONN_TIMEOUT_MS <= (1 + CAL_CONN_LATENCY) * CAL_CONN_INTERVAL_MAX_MS * 2
#error "caliper_config.h: CAL_CONN_TIMEOUT_MS must be more than 2 x (1 + CAL_CONN_LATENCY) x CAL_CONN_INTERVAL_MAX_MS, or Bluetooth refuses the values"
#endif
#if CAL_SLOT_0_CONNFIX < 0 || CAL_SLOT_0_CONNFIX > 1 || CAL_SLOT_1_CONNFIX < 0 || \
	CAL_SLOT_1_CONNFIX > 1 || CAL_SLOT_2_CONNFIX < 0 || CAL_SLOT_2_CONNFIX > 1 || \
	CAL_SLOT_3_CONNFIX < 0 || CAL_SLOT_3_CONNFIX > 1
#error "caliper_config.h: CAL_SLOT_n_CONNFIX must be 0 or 1"
#endif
#if CAL_VPOS_BASE < 1 || CAL_VPOS_BASE > 200
#error "caliper_config.h: CAL_VPOS_BASE must be 1..200 (the number of keys of the physical layout)"
#endif
#if CAL_SLOT_0_ALWAYS < 0 || CAL_SLOT_0_ALWAYS > 1 || CAL_SLOT_1_ALWAYS < 0 || \
	CAL_SLOT_1_ALWAYS > 1 || CAL_SLOT_2_ALWAYS < 0 || CAL_SLOT_2_ALWAYS > 1 || \
	CAL_SLOT_3_ALWAYS < 0 || CAL_SLOT_3_ALWAYS > 1
#error "caliper_config.h: CAL_SLOT_n_ALWAYS must be 0 or 1"
#endif
#if CAL_SLOT_0_KEYFIX < 0 || CAL_SLOT_0_KEYFIX > 1 || CAL_SLOT_1_KEYFIX < 0 || \
	CAL_SLOT_1_KEYFIX > 1 || CAL_SLOT_2_KEYFIX < 0 || CAL_SLOT_2_KEYFIX > 1 || \
	CAL_SLOT_3_KEYFIX < 0 || CAL_SLOT_3_KEYFIX > 1
#error "caliper_config.h: CAL_SLOT_n_KEYFIX must be 0 or 1"
#endif
#if CAL_MAX_REPORTS < 1 || CAL_MAX_REPORTS > 16
#error "caliper_config.h: CAL_MAX_REPORTS must be 1..16"
#endif
#if CAL_REPORT_MAP_SIZE < 64 || CAL_REPORT_MAP_SIZE > 2048
#error "caliper_config.h: CAL_REPORT_MAP_SIZE must be 64..2048"
#endif
#if CAL_SCAN_WINDOW_MS > CAL_SCAN_INTERVAL_MS
#error "caliper_config.h: CAL_SCAN_WINDOW_MS must not be larger than CAL_SCAN_INTERVAL_MS"
#endif
