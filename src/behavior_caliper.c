/* korz-caliper: &cal <command>, see include/dt-bindings/korz/caliper.h */
#define DT_DRV_COMPAT korz_behavior_caliper

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <korz/caliper.h>
#include <dt-bindings/korz/caliper.h>

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

static int on_cal_pressed(struct zmk_behavior_binding *binding,
                          struct zmk_behavior_binding_event event) {
    uint8_t cmd = binding->param1 & 0xFF;
    uint8_t slot = (binding->param1 >> 8) & 0xFF;

    if (slot >= korz_caliper_slot_count()) {
        return -EINVAL;
    }
    switch (cmd) {
    case CAL_FORGET:
        korz_caliper_slot_forget(slot);
        break;
    case CAL_ONOFF:
        korz_caliper_slot_set_enabled(slot, !korz_caliper_slot_is_enabled(slot));
        break;
    case CAL_ON:
        korz_caliper_slot_set_enabled(slot, true);
        break;
    case CAL_OFF:
        korz_caliper_slot_set_enabled(slot, false);
        break;
    case CAL_SEARCH:
        korz_caliper_slot_search(slot);
        break;
    case CAL_REST:
        korz_caliper_slot_rest(slot);
        break;
    default:
        return -ENOTSUP;
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_cal_released(struct zmk_behavior_binding *binding,
                           struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_caliper_driver_api = {
    .binding_pressed = on_cal_pressed,
    .binding_released = on_cal_released,
};

#define CAL_INST(n)                                                                                \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_caliper_driver_api);

DT_INST_FOREACH_STATUS_OKAY(CAL_INST)

#endif
