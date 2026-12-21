#!/bin/sh
# host test: the module's values come from config/caliper_config.h or the defaults; mistakes stop the build
set -e
cd "$(dirname "$0")"
T=/tmp/cal_values_test; rm -rf $T && mkdir -p $T/none $T/set $T/bad $T/tpl $T/stub/dt-bindings/zmk
SRC=../../src
printf '#define ENTER 1\n#define TAB 2\n#define SPACE 3\n' > $T/stub/dt-bindings/zmk/keys.h
cat > $T/m.c <<'C'
#include <stdio.h>
#include "caliper_config_load.h"
int main(void) { printf("%d %d %d %d %d %d %d %s %s %d%d %s %d%d\n", CAL_MAX_REPORTS, CAL_REPORT_MAP_SIZE, CAL_SEARCH_MINUTES, CAL_SEARCH_AT_BOOT, CAL_HUNT_SCAN_INTERVAL_MS, CAL_HUNT_SCAN_WINDOW_MS, CAL_SLOTS, CAL_SLOT_0_NAME, CAL_SLOT_1_NAME, CAL_SLOT_0_KEYFIX, CAL_SLOT_1_KEYFIX, CAL_SLOT_1_PREFIX, CAL_SLOT_0_READING, CAL_SLOT_1_READING); return 0; }
C
CC="cc -std=gnu11 -Wall -Wextra -Werror -I$T/stub -I$SRC"
$CC -I$T/none -o $T/a $T/m.c && [ "$($T/a)" = "8 512 5 1 60 50 3 CALIPER NUMPAD 10  10" ] || { echo "FAIL: defaults"; exit 1; }
printf '#define CAL_MAX_REPORTS 4\n#define CAL_REPORT_MAP_SIZE 1024\n#define CAL_SEARCH_MINUTES 15\n#define CAL_SEARCH_AT_BOOT 0\n#define CAL_HUNT_SCAN_INTERVAL_MS 100\n#define CAL_HUNT_SCAN_WINDOW_MS 20\n#define CAL_SLOTS 2\n#define CAL_SLOT_1_NAME "KP"\n#define CAL_SLOT_1_KEYFIX 1\n#define CAL_SLOT_1_PREFIX "Num"\n#define CAL_SLOT_1_READING 1\n' > $T/set/caliper_config.h
$CC -I$T/set -o $T/b $T/m.c && [ "$($T/b)" = "4 1024 15 0 100 20 2 CALIPER KP 11 Num 11" ] || { echo "FAIL: config values"; exit 1; }
cp ../../caliper_config.h $T/tpl/ && $CC -I$T/tpl -o $T/c $T/m.c && [ "$($T/c)" = "8 512 5 1 60 50 3 CALIPER NUMPAD 10  10" ] || { echo "FAIL: template changes defaults"; exit 1; }
for v in "CAL_MAX_REPORTS 0" "CAL_MAX_REPORTS 17" "CAL_REPORT_MAP_SIZE 63" "CAL_REPORT_MAP_SIZE 4096" "CAL_SEARCH_MINUTES 2000" "CAL_SEARCH_MINUTES -1" "CAL_SEARCH_AT_BOOT 2" "CAL_HUNT_SCAN_INTERVAL_MS 2" "CAL_HUNT_SCAN_WINDOW_MS 100" "CAL_SLOTS 0" "CAL_SLOTS 5" "CAL_SLOT_1_KEYFIX 2" "CAL_SLOT_2_READING 3"; do
	echo "#define $v" > $T/bad/caliper_config.h
	if $CC -I$T/bad -o /dev/null $T/m.c 2>$T/e; then echo "FAIL: $v accepted"; exit 1; fi
	grep -q "must be" $T/e || { echo "FAIL: no clear message for $v"; exit 1; }
done
echo "caliper values: ok"
