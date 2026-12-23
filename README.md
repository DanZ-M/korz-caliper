# korz-caliper

A ZMK module for a dongle (split central). The dongle connects to a Bluetooth LE device that
types like a keyboard, for example an iGaging OriginCal wireless caliper. It changes the keys you
choose (Enter → Tab, drop Space, ...) and sends the readings to the computer as if they were
typed on the keyboard. The output goes over USB or the active Bluetooth profile, whatever the
keyboard is using at the time.

It does the same job as a separate HID Remapper dongle: the caliper pairs with the korz dongle and
needs no software on the computer.

## Wiring it into a ZMK config (dongle build only)

1. `config/west.yml`: add the repo as a project, like keyfx:
   ```yaml
       - name: korz-caliper
         remote: DanZ-M
         revision: main
   ```
2. Copy `caliper_config.h` to `config/caliper_config.h` and edit it there. If the file is
   missing, the module uses the defaults shown in it.
3. In the dongle's `.conf`, enable the module and add one Bluetooth link and one bond for the
   caliper (a dongle with 2 halves and 5 profiles goes from 7 to 8):
   ```
   CONFIG_KORZ_CALIPER=y
   CONFIG_BT_MAX_CONN=8
   CONFIG_BT_MAX_PAIRED=8
   ```
4. Optional, in the keymap: `#include <dt-bindings/korz/caliper.h>` and
   `#include <behaviors/caliper.dtsi>`, then bind `&cal CAL_FORGET` (forget the caliper so a new
   one can pair) and/or `&cal CAL_ONOFF` (switch the bridge off/on). `CAL_ON` and `CAL_OFF` are
   also available.

Flash the dongle only; the halves don't change.

## Pairing

- Unpair the caliper from anything else first: the HID Remapper dongle and the PC's Bluetooth.
- Put the caliper in pairing mode, close to the dongle. When nothing is paired yet, the dongle
  takes the first Bluetooth keyboard-type device it sees that passes `CAL_NAME_PREFIX` and
  `CAL_PAIR_MIN_RSSI`, then remembers it.
- After that it reconnects to that caliper by itself whenever the caliper wakes up.
- To change calipers: `&cal CAL_FORGET`, then `&cal CAL_SEARCH` (the search is not opened by forget), or `&bt BT_CLR_ALL` on the dongle (that also clears
  the computers).

## How it works

- `src/caliper_link.c` handles scanning, connecting, pairing and remembering the address
  (settings key `korz_cal/addr`). ZMK's split central assumes it owns the radio scanner, so its
  `bt_le_scan_start/stop` calls are wrapped at link time: one scan serves both, ZMK always sees
  every advertisement first, and a stop is real when either side opens a link.
- `src/caliper_hogp.c` is a small HID-over-GATT client. It finds the HID service, reads the
  report references and the report map, and subscribes to the input reports.
- `src/caliper_keys.c` parses the report map (modifier bitmap, key array, NKRO bitmap) and turns
  report changes into ZMK keycode events after `CAL_KEYPAD_TO_DIGITS` and `CAL_REMAP`. Other
  listeners (HID, caps word, keyfx) see the keys like keyboard keys. If there's no usable report
  map, 8-byte reports are read as the standard keyboard report.
- `include/korz/caliper.h` lets other modules (keyfx, e-paper) read the state: off / searching /
  setup / ready.

## Limits

- ZMK builds the Bluetooth stack for "LE Secure Connections only" pairing. A device that can
  only do the older legacy pairing fails with `pairing/encryption failed (err 4)`. For those,
  add to the dongle's `.conf`:
  ```
  CONFIG_KORZ_CALIPER_LEGACY_PAIRING=y
  CONFIG_BT_SMP_MIN_ENC_KEY_SIZE=7
  ```
  This compiles legacy pairing back into the Bluetooth host library (see `src/legacy_pairing.h`).
  Computers and halves that support Secure Connections still use it. The stored bond size
  changes, so the dongle forgets every bond on the first boot with it on (and again when it is
  switched off): settings-reset the dongle and both halves, then re-pair the computers.
- With `CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING`, ZMK queues a battery event with an
  invalid half number whenever the caliper's link drops. The module wraps
  `zmk_split_transport_central_peripheral_event_handler` and drops those events. After a ZMK
  update, check that this function still exists with the same signature.
- Only keyboard keys are passed on (HID page 7). Media keys and mouse reports from the device are
  ignored.

## Debugging

Build the dongle with the `zmk-usb-logging` snippet and `CONFIG_KORZ_CALIPER_LOG_LEVEL_DBG=y`.
Every log line starts with `caliper:`. The debug level also dumps the device's report map.


## Device slots

Up to four devices at once (`CAL_SLOTS`, default 3): slot 0 is the caliper, slot 1 a numpad, slot 2 free. Each has its own
pairing, search window and hunt; names, name filters and key handling are in section 1b of `caliper_config.h`.

- Keys: `&cal CAL_SEARCH` is for slot 0 as before; for another slot write `&cal CAL_SLOT(1, CAL_SEARCH)` (also
  `CAL_FORGET`, `CAL_REST`, `CAL_ON`, `CAL_OFF`, `CAL_ONOFF`).
- Pairing the numpad: `&cal CAL_SLOT(1, CAL_SEARCH)`, put the numpad in pairing mode. Pair one device at a time: a new device
  goes to the first searching, unpaired slot whose `CAL_SLOT_n_PREFIX` fits.
- Forget only forgets (no search is opened, or a device that is still on would be taken straight back). Pressing search on an unpaired slot closes the search of the other unpaired slots, so the new device goes to the slot you chose.
- At power-on only paired slots, and slot 0, look for their device; the others wait for their search key.
- Always: with "always" on, a slot with a paired device looks for it all the time, so the keyboard listens for it whenever it appears (at work). Off, it looks only inside the search window of `CAL_SEARCH_MINUTES` (at home, no radio time spent on a device that is away). Switch it per slot on the connections screen (key `A`); the dongle remembers it (`korz_cal/always<n>`). `CAL_SLOT_n_ALWAYS` is the value before the first choice (default 0). Rest closes the window only; it does not stop "always".
- Connection values: the numpad asks for latency 100 with a timeout of 300 ms, which Bluetooth refuses (the timeout must be more than 2 x (1 + latency) x interval). With `CAL_SLOT_n_CONNFIX 1` (default for slot 1) the dongle asks the device, once it is ready, for `CAL_CONN_*` values (15-30 ms, latency 10, timeout 2 s). A device that sleeps or is switched off still drops its link: that is normal and it reconnects.
- `CAL_SLOT_n_KEYFIX 0` (default for slots 1-3) sends the device's keys unchanged; slot 0 goes through `CAL_REMAP`.
- Pairings are saved as `korz_cal/addr` (slot 0, as before) and `korz_cal/addr1` ... `addr3`. Every pairing also takes a
  Bluetooth bond: the dongle's `.conf` needs `CONFIG_BT_MAX_PAIRED` of at least halves + profiles + slots (10 is enough).
- Only keyboard reports are used; media keys, scroll and the mouse part of a numpad are ignored for now.

## For displays and lights

`korz/caliper.h` raises `korz_caliper_changed` (state and on/off) whenever either changes; korz-epaper draws it between the halves and keyfx has the rule source `CI_CALIPER_ON`.

## Values

The `.conf` only holds the switches (`CONFIG_KORZ_CALIPER=y`, `CONFIG_KORZ_CALIPER_LEGACY_PAIRING`). Every number is
in `config/caliper_config.h`; what it leaves out takes the default in `src/caliper_config_load.h`, and a value out of
range stops the build with a message. The two buffer sizes, `CAL_MAX_REPORTS` (default 8, 1..16) and
`CAL_REPORT_MAP_SIZE` (default 512 bytes, 64..2048), were `CONFIG_KORZ_CALIPER_MAX_REPORTS` and
`CONFIG_KORZ_CALIPER_REPORT_MAP_SIZE` before; remove those lines from any `.conf`.

## When it searches

The dongle looks for the caliper only inside a **search window**: `CAL_SEARCH_MINUTES` (default 5) after power-on
(`CAL_SEARCH_AT_BOOT`), and after each press of `&cal CAL_SEARCH`. When the window closes the dongle rests: no
scanning for the caliper. A caliper that is connected then stays connected; if it goes to sleep and drops, it is
not looked for again until the next window. `&cal CAL_REST` closes the window at once. `CAL_SEARCH_MINUTES 0`
searches all the time, as before. Forgetting the device (`&cal CAL_FORGET`) and switching the bridge on
(`&cal CAL_ON`) also open a window.

Add the keys where you want them, for example on the macro layer: `&cal CAL_SEARCH` and `&cal CAL_REST`.

## Hunting

`korz_caliper_hunt(seconds)` (called by the korz-conn module when a profile linked to the caliper is
selected) scans harder (`CAL_HUNT_SCAN_INTERVAL_MS` / `CAL_HUNT_SCAN_WINDOW_MS`) for that time, also
when the search window is closed.

## Virtual key positions (the keys of a device in your keymap)

With a file `config/devices/slotN.h` (template: `devices/slot1.h` here) the keys of that device slot become key positions of
ZMK's keymap, after the physical keys. What each one does is a normal binding, so it can be anything the keymap can do. The
volume knob of the numpad arrives as consumer usages and works the same way. A key without a line in the file is typed as before;
no file, nothing changes.

Layers: ZMK looks for a binding from the highest active layer down; a position with no binding in a layer passes on to the next one
(the log shows a warning, nothing else). So put the bindings in the first layer (layer 0, always active) and they work on every
layer; put some in another layer too to make a key behave differently there. Do not use an always-on top layer: it becomes
the "highest active layer", which layer-limited combos and layer colours look at.

Setup, once: the dongle's matrix transform needs the extra positions (`korz_vpos.dtsi`, 24 of them) and layer 0 of the keymap the three lines
that include the table (see the template). `CAL_VPOS_BASE` (default 42) is the number of physical keys. If the table has more lines than
the keymap has positions, the build stops and says so.

A numpad report that is not a keyboard report (consumer, mouse, pointer) shows up in the log as "report id N, M bytes ..." the first times,
which tells what the device sends. Consumer reports of 2 bytes (one 16-bit usage) are read when the slot has `C` lines.
