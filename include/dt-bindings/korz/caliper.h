/* korz-caliper: commands for &cal */
#pragma once

#define CAL_FORGET 0 /* forget the paired device, pair the next one that advertises */
#define CAL_ONOFF  1 /* switch the bridge on/off */
#define CAL_ON     2
#define CAL_OFF    3
#define CAL_SEARCH 4 /* open a search window (CAL_SEARCH_MINUTES) */
#define CAL_REST   5 /* close the search window now */
/* A command for another device slot: &cal CAL_SLOT(1, CAL_SEARCH). Without it the command is for slot 0. */
#define CAL_SLOT(n, cmd) ((cmd) | ((n) << 8))
