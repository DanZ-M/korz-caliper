/* ===========================================================================
 * caliper_config.h - the ONE file you edit for the korz-caliper module.
 * Copy it to your ZMK config folder (config/caliper_config.h, next to keyfx_config.h).
 * Without it the module uses the defaults written here.
 *
 * WHAT THE MODULE DOES
 *   The dongle connects to a Bluetooth LE device that types like a keyboard (the caliper),
 *   changes the keys listed in section 3 and sends everything to the computer as if typed on
 *   the keyboard: USB or the active Bluetooth profile, whatever the keyboard uses right now.
 *
 * CONTENTS
 *   1. Which device        how a new device is recognised (first pairing)
 *   2. Searching           how often the dongle looks for it
 *   3. Key changes         Enter -> Tab, drop Space, ...
 *   4. Buffers             limits for what is read from the device (rarely changed)
 *
 * RULES FOR EDITING
 *   - Key names are ZMK's (the ones you use in the keymap): ENTER, TAB, SPACE, N1, KP_N1, ...
 *     Modifiers work on the right side too: LS(TAB) is Shift+Tab.
 *   - Every line of CAL_REMAP except the last ends with a backslash \ and nothing after it.
 * =========================================================================== */


/* ===========================================================================
 * 1. WHICH DEVICE
 * When nothing is paired yet, the first device that advertises as a Bluetooth keyboard (HID)
 * and passes these filters is connected, paired and remembered. After that only that device is
 * used, until it is forgotten (&cal CAL_FORGET, or &bt BT_CLR_ALL on the dongle).
 * Put the caliper in pairing mode close to the dongle.
 * =========================================================================== */

#define CAL_NAME_PREFIX     ""   /* "" = any name. Example: "Origin" takes only names starting
                                    with Origin (only works if the device sends its name in the
                                    advertising packet; leave "" if pairing never happens)   */
#define CAL_PAIR_MIN_RSSI   -70  /* first pairing only: ignore devices weaker than this (dBm).
                                    -70 = roughly within a metre or two. -127 = no limit.    */


/* ===========================================================================
 * 2. SEARCHING
 * While the caliper is not connected the dongle listens for it in short windows.
 * A shorter interval reconnects faster after the caliper wakes up, a longer one leaves more
 * radio time to the halves. While a half is missing, ZMK's faster scan is used for both.
 * =========================================================================== */

#define CAL_SCAN_INTERVAL_MS  320  /* 3 - 10240 */
#define CAL_SCAN_WINDOW_MS    30   /* 3 - interval */
#define CAL_START_DELAY_MS    2000 /* after power-on, before the first search                 */

/* WHEN TO SEARCH
 * A search is a window: the dongle looks for the caliper (and reconnects it after it slept) for
 * CAL_SEARCH_MINUTES, then rests: no scanning for it, so more radio time for the halves and less
 * power. A caliper that is connected when the window ends stays connected.
 * Start a window with the key &cal CAL_SEARCH, end it early with &cal CAL_REST. */
#define CAL_SEARCH_MINUTES    5    /* 0 = never rest, search all the time (as before); 1 - 1440 */
#define CAL_SEARCH_AT_BOOT    1    /* 1 = open a window after power-on, 0 = wait for the key    */

/* HUNTING: a short, harder search, started by the connection manager when you select a Bluetooth
 * profile that is linked to the caliper (see conn_config.h). The scanner listens longer. The
 * window can be at most the interval; equal values listen all the time (uses more power).   */
#define CAL_HUNT_SCAN_INTERVAL_MS 60 /* 3 - 10240 */
#define CAL_HUNT_SCAN_WINDOW_MS   50 /* 3 - interval */


/* ===========================================================================
 * 3. KEY CHANGES
 * CAL_KEYPAD_TO_DIGITS 1: keypad digits, keypad dot/minus and keypad Enter become the normal
 *   ones before the table below is applied, so readings do not depend on Num Lock.
 * CAL_REMAP: { key the caliper sends, key the computer gets }.
 *   CAL_DROP as the second key means "send nothing".
 *   Keys not listed go through unchanged.
 * =========================================================================== */

#define CAL_KEYPAD_TO_DIGITS  1

#define CAL_REMAP                \
    { ENTER, TAB },              \
    { SPACE, CAL_DROP }


/* ===========================================================================
 * 4. BUFFERS
 * RAM the module keeps for what it reads from the device. Leave as is, unless the log (with
 * CONFIG_KORZ_CALIPER_LOG_LEVEL_DBG=y) says "more reports than CAL_MAX_REPORTS" or
 * "report map larger than CAL_REPORT_MAP_SIZE".
 * =========================================================================== */

#define CAL_MAX_REPORTS      8    /* most HID report characteristics read, 1 - 16               */
#define CAL_REPORT_MAP_SIZE  512  /* largest HID report map (descriptor) kept, bytes, 64 - 2048 */
