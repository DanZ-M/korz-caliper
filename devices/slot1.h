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
 * The same lines go into the keymap, in the first layer, after the last physical key:
 *     #define VK(kind, usage, binding) binding
 *     #include "devices/slot1.h"
 *     #undef VK
 * so a change here changes both. Each line needs a position in the dongle's matrix transform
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
