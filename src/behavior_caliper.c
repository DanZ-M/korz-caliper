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
    switch (binding->param1) {
    case CAL_FORGET:
        korz_caliper_forget();
        break;
    case CAL_ONOFF:
        korz_caliper_set_enabled(!korz_caliper_is_enabled());
        break;
    case CAL_ON:
        korz_caliper_set_enabled(true);
        break;
    case CAL_OFF:
        korz_caliper_set_enabled(false);
        break;
    case CAL_SEARCH:
        korz_caliper_search();
        break;
    case CAL_REST:
        korz_caliper_rest();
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
