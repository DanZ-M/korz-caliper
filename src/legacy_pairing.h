/*
 * korz-caliper, CONFIG_KORZ_CALIPER_LEGACY_PAIRING: force-included into every file of Zephyr's
 * Bluetooth host library, after Zephyr's autoconf.h. ZMK selects BT_SMP_SC_PAIR_ONLY, which
 * compiles legacy pairing out of the stack; undefining it here compiles it back in for the whole
 * host library (smp.c, keys.c, id.c, ...), so every file agrees on the key layout.
 */
#undef CONFIG_BT_SMP_SC_PAIR_ONLY
