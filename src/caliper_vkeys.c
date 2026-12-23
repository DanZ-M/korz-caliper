/*
 * korz-caliper: virtual key positions. A device slot with a table in config/devices/slotN.h hands
 * its keys to ZMK's keymap as key positions after the ones of the physical keys, so the
 * keymap decides what each key does (&kp, &mo, hold-taps, macros, ...). Position
 * = CAL_VPOS_BASE + the number of the line in the tables, counted over slot0.h, slot1.h, slot2.h,
 * slot3.h in this order (the files that exist). A key that is not in the table is typed as before.
 *
 * The same lines give the bindings in the keymap (see the README), so a table is one place only.
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/matrix.h>

#include "caliper_internal.h"
#include "caliper_config_load.h"

LOG_MODULE_DECLARE(korz_caliper, CONFIG_KORZ_CALIPER_LOG_LEVEL);

enum { VK_K = 0, VK_C = 1 }; /* keyboard usage, consumer usage */

struct vk {
	uint8_t slot;
	uint8_t page;
	uint16_t usage;
};

/* VK(kind, usage, binding): the binding is for the keymap, not read here */
#define VK(kind, usage, binding) {CAL_VK_SLOT, VK_##kind, usage},
#define NPC(...) /* a combo of the same file: for the keymap only */
#define NPB(...) /* a behavior of the same file: for the keymap only */

static const struct vk vks[] = {
#if __has_include("devices/slot0.h")
#define CAL_VK_SLOT 0
#include "devices/slot0.h"
#undef CAL_VK_SLOT
#endif
#if __has_include("devices/slot1.h")
#define CAL_VK_SLOT 1
#include "devices/slot1.h"
#undef CAL_VK_SLOT
#endif
#if __has_include("devices/slot2.h")
#define CAL_VK_SLOT 2
#include "devices/slot2.h"
#undef CAL_VK_SLOT
#endif
#if __has_include("devices/slot3.h")
#define CAL_VK_SLOT 3
#include "devices/slot3.h"
#undef CAL_VK_SLOT
#endif
	{0xFF, 0, 0}, /* the end; also keeps the table from being empty */
};

#undef VK
#undef NPC
#undef NPB

#define VK_COUNT ((int)ARRAY_SIZE(vks) - 1)

BUILD_ASSERT(VK_COUNT == 0 || CAL_VPOS_BASE + VK_COUNT <= ZMK_KEYMAP_LEN,
	     "config/devices/slotN.h has more lines than the keymap has positions: add virtual "
	     "positions to the dongle's matrix transform (korz_vpos.dtsi) or lower CAL_VPOS_BASE");

bool cal_vkey_send(uint8_t slot, uint8_t page, uint16_t usage, bool pressed)
{
	for (int i = 0; i < VK_COUNT; i++) {
		if (vks[i].slot == slot && vks[i].page == page && vks[i].usage == usage) {
			uint32_t pos = CAL_VPOS_BASE + i;

			LOG_DBG("%s: %s %s 0x%x -> position %d", korz_caliper_slot_name(slot),
				page ? "consumer" : "key", pressed ? "down" : "up", usage, pos);
			raise_zmk_position_state_changed(
				(struct zmk_position_state_changed){
					.source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
					.position = pos,
					.state = pressed,
					.timestamp = k_uptime_get(),
				});
			return true;
		}
	}
	return false;
}

bool cal_vkey_has_page(uint8_t slot, uint8_t page)
{
	for (int i = 0; i < VK_COUNT; i++) {
		if (vks[i].slot == slot && vks[i].page == page) {
			return true;
		}
	}
	return false;
}
