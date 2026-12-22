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
 *   1b. Device slots       caliper, numpad, ... each with its own pairing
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
 * 1b. DEVICE SLOTS
 * Up to 4 devices at once, each in its own slot with its own pairing: slot 0 is the caliper,
 * the others can be a numpad, a second caliper, ... Keys for a slot other than 0 name the slot:
 *   &cal CAL_SLOT(1, CAL_SEARCH)     &cal CAL_SLOT(1, CAL_FORGET)     &cal CAL_SLOT(1, CAL_REST)
 * (with no CAL_SLOT the key is for slot 0, so existing keys do not change).
 * To pair a device: press ITS slot's search key, then put the device in pairing mode.
 * Forget (&cal CAL_FORGET, or CAL_SLOT(n, CAL_FORGET)) only forgets: switch the old device off,
 * then press the search key of the slot that should get the new one.
 * Pair one device at a time: a new device goes to the first searching slot whose name filter fits.
 * At power-on only paired slots (and slot 0) look for their device; the others wait for the key.
 *
 *   CAL_SLOTS            how many slots are used, 1 - 4 (a smaller number saves RAM)
 *   CAL_SLOT_n_NAME      the name used in the log (and later on the connections screen)
 *   CAL_SLOT_n_PREFIX    only devices whose name starts with this are taken for the slot; "" = any.
 *                        Slot 0 uses CAL_NAME_PREFIX above.
 *   CAL_SLOT_n_KEYFIX    1 = this device's keys go through section 3 (keypad to digits, CAL_REMAP),
 *                        0 = they go to the computer as they are (use for a numpad)
 *   CAL_SLOT_n_ALWAYS    1 = look for the paired device all the time (not only for CAL_SEARCH_MINUTES). The
 *                        connections screen switches it per slot (key A) and the dongle remembers the choice;
 *                        this is the value before the first choice. Costs radio time and battery while the device is away.
 *   CAL_SLOT_n_CONNFIX  1 = once connected, ask the device for the connection values below (CAL_CONN_*). Some
 *                        devices ask for values Bluetooth refuses (the numpad: latency 100, timeout 300 ms).
 *   CAL_SLOT_n_READING   1 = this device's keys can go to the calculator as a reading
 * =========================================================================== */

#define CAL_SLOTS            3

#define CAL_SLOT_0_NAME      "CALIPER"
#define CAL_SLOT_0_PREFIX    CAL_NAME_PREFIX
#define CAL_SLOT_0_KEYFIX    1
#define CAL_SLOT_0_READING   1
#define CAL_SLOT_0_ALWAYS    0
#define CAL_SLOT_0_CONNFIX   0

#define CAL_SLOT_1_NAME      "NUMPAD"
#define CAL_SLOT_1_PREFIX    ""
#define CAL_SLOT_1_KEYFIX    0
#define CAL_SLOT_1_READING   0
#define CAL_SLOT_1_ALWAYS    0
#define CAL_SLOT_1_CONNFIX   1

#define CAL_SLOT_2_NAME      "DEVICE 3"
#define CAL_SLOT_2_PREFIX    ""
#define CAL_SLOT_2_KEYFIX    0
#define CAL_SLOT_2_READING   0
#define CAL_SLOT_2_ALWAYS    0
#define CAL_SLOT_2_CONNFIX   0

#define CAL_SLOT_3_NAME      "DEVICE 4"
#define CAL_SLOT_3_PREFIX    ""
#define CAL_SLOT_3_KEYFIX    0
#define CAL_SLOT_3_READING   0
#define CAL_SLOT_3_ALWAYS    0
#define CAL_SLOT_3_CONNFIX   0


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

/* 1c. CONNECTION VALUES (for the slots with CAL_SLOT_n_CONNFIX 1) ---------------------------
 * The timeout must be more than 2 x (1 + latency) x interval max, or Bluetooth refuses them.
 * A larger latency saves the device's battery but delays the first key after a pause.      */
#define CAL_CONN_INTERVAL_MIN_MS 15   /* 8 - max */
#define CAL_CONN_INTERVAL_MAX_MS 30   /* min - 4000 */
#define CAL_CONN_LATENCY         10   /* 0 - 499 */
#define CAL_CONN_TIMEOUT_MS      2000 /* 100 - 32000 */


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
