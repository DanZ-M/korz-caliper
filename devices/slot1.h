/*
 * config/devices/slot1.h  -  the keys of device slot 1 (the NUMPAD) as virtual key positions.
 *
 * One line = one key position, in this order (the first line is position CAL_VPOS_BASE, the next one
 * the following position, and so on; slot0.h comes before slot1.h if both exist).
 *
 *     VK(kind, usage, binding)
 *
 *   kind     K = a keyboard key (what the device sends: keypad keys are 0x53 - 0x63)
 *            C = a consumer key (volume, play, ... : 0xE9 volume up, 0xEA down, 0xE2 mute, 0xCD play/pause,
 *                0xB5 next, 0xB6 previous)
 *   usage    the HID usage number the device sends
 *   binding  what the keymap does with it: any binding, as in a layer (&kp KP_N1, &kp LC(C), &mo 2, ...)
 *
 * A key of the device that has no line here is typed as before. Delete the file to go back to that for all keys.
 *
 * The same lines go into the keymap twice, so the keys and the combos stay in this file:
 *   - in layer 0 (the first layer), after the last physical key:
 *         #define VK(kind, usage, binding) binding
 *         #define NPC(...)
 *         #include "devices/slot1.h"
 *         #undef VK
 *         #undef NPC
 *   - in the combos node of the keymap, after the other combos:
 *         #define VK(kind, usage, binding)
 *         #define NPC(name, delay, keys, bind) name { timeout-ms = <delay>; key-positions = <keys>; bindings = <bind>; slow-release; };
 *         #include "devices/slot1.h"
 *         #undef VK
 *         #undef NPC
 * so a change here changes the keymap too. Each line needs a position in the dongle's matrix transform
 * (korz_vpos.dtsi has 24); if you add lines, add positions there.
 */
VK(K, 0x53, &kp KP_NUMLOCK)
VK(K, 0x54, &kp KP_SLASH)
VK(K, 0x55, &kp KP_ASTERISK)
VK(K, 0x56, &kp KP_MINUS)
VK(K, 0x57, &kp KP_PLUS)
VK(K, 0x58, &kp KP_ENTER)
VK(K, 0x59, &kp KP_N1)
VK(K, 0x5A, &kp KP_N2)
VK(K, 0x5B, &kp KP_N3)
VK(K, 0x5C, &kp KP_N4)
VK(K, 0x5D, &kp KP_N5)
VK(K, 0x5E, &kp KP_N6)
VK(K, 0x5F, &kp KP_N7)
VK(K, 0x60, &kp KP_N8)
VK(K, 0x61, &kp KP_N9)
VK(K, 0x62, &kp KP_N0)
VK(K, 0x63, &kp KP_DOT)
VK(K, 0x2A, &kp BSPC)
VK(C, 0xE9, &kp C_VOL_UP)
VK(C, 0xEA, &kp C_VOL_DN)
VK(C, 0xE2, &kp C_MUTE)
VK(C, 0xCD, &kp C_PP)
VK(C, 0xB5, &kp C_NEXT)
VK(C, 0xB6, &kp C_PREV)

/*
 * COMBOS of the numpad: NPC(name, timeout ms, positions, binding). The positions are the lines above, counted from 0,
 * plus 42: change the numbers below if you add, remove or move lines. They work on every layer.
 */
#define NP_STAR 44 /* 0x55 */
#define NP_7    54 /* 0x5F */
#define NP_8    55 /* 0x60 */
#define NP_9    56 /* 0x61 */

NPC(NPBSP, 40, NP_9 NP_STAR, &kp BSPC)
NPC(NPSTB, 40, NP_7 NP_8, &kp LS(TAB))
NPC(NPTAB, 40, NP_8 NP_9, &kp TAB)
