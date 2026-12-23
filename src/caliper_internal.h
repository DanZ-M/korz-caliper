/* korz-caliper: shared between the source files of the module only */
#pragma once

#include <zephyr/bluetooth/conn.h>
#include <korz/caliper.h>

/* caliper_link.c: connection side */
void cal_link_setup_done(uint8_t slot, struct bt_conn *conn, bool ok);

/* caliper_hogp.c: HID-over-GATT client */
void cal_hogp_start(uint8_t slot, struct bt_conn *conn);
void cal_hogp_reset(uint8_t slot);

/* caliper_keys.c: reports -> ZMK key events */
void cal_keys_layout_reset(uint8_t slot);
int cal_keys_parse_map(uint8_t slot, const uint8_t *map, uint16_t len);
void cal_keys_report(uint8_t slot, uint8_t report_id, const uint8_t *data, uint16_t len); /* any thread */
void cal_keys_release_all(uint8_t slot);                                                   /* any thread */

/* caliper_vkeys.c: keys of a device that ZMK's keymap handles, as virtual key positions.
 * page: 0 = keyboard usage, 1 = consumer usage. Returns true when the usage has a position
 * (config/devices/slotN.h); the caller then must not type it itself. */
bool cal_vkey_send(uint8_t slot, uint8_t page, uint16_t usage, bool pressed);
bool cal_vkey_has_page(uint8_t slot, uint8_t page);
