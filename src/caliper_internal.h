/* korz-caliper: shared between the source files of the module only */
#pragma once

#include <zephyr/bluetooth/conn.h>
#include <korz/caliper.h>

/* caliper_link.c: connection side */
void cal_link_setup_done(struct bt_conn *conn, bool ok);

/* caliper_hogp.c: HID-over-GATT client */
void cal_hogp_start(struct bt_conn *conn);
void cal_hogp_reset(void);

/* caliper_keys.c: reports -> ZMK key events */
void cal_keys_layout_reset(void);
int cal_keys_parse_map(const uint8_t *map, uint16_t len);
void cal_keys_report(uint8_t report_id, const uint8_t *data, uint16_t len); /* any thread */
void cal_keys_release_all(void);                                           /* any thread */
