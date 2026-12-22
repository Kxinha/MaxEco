#!/bin/bash
# Unprivileged test of maxeco-helper against a fake sysfs tree.
set -u
if [ "$(id -u)" = 0 ]; then echo "Run unprivileged so fake sysfs is used" >&2; exit 1; fi
HELPER=${1:-build/maxeco-helper}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
unset MAXECO_SYSTEMCTL
export MAXECO_SYSROOT=$T/root MAXECO_RUNDIR=$T/run MAXECO_NO_NVML=1
C=$T/root/sys/devices/system/cpu/cpufreq
fail=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2' want '$3'"; fail=1; fi; }
mk() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" > "$1"; }
for i in $(seq 0 15); do
  P=$C/policy$i
  mk $P/scaling_available_governors "performance powersave"
  mk $P/scaling_governor performance
  mk $P/energy_performance_preference performance
  mk $P/cpuinfo_min_freq 603379
  mk $P/cpuinfo_max_freq 5271622
  mk $P/scaling_max_freq 5271622
done
mk $C/policy5/scaling_max_freq 2000000   # the user already capped this one below 50 %
mk $C/boost 1
D=$T/root/sys/class/drm
# integrated AMD GPU, no screen, no power cap
mk $D/card1/device/vendor 0x1002
mk $D/card1/device/power_dpm_force_performance_level auto
mk $D/card1-DP-1/status disconnected
mk $D/card2/device/vendor 0x10de
# AMD card driving a screen, with a power cap (microwatts)
mk $D/card3/device/vendor 0x1002
mk $D/card3/device/power_dpm_force_performance_level auto
A=$D/card3/device/hwmon/hwmon9
mk $A/power1_cap 200000000
mk $A/power1_cap_default 220000000
mk $A/power1_cap_min 100000000
mk $A/power1_cap_max 250000000
mk $D/card3-HDMI-A-1/status connected
# motherboard fan chip: fans on channels 2 and 4, nothing on 1, CPU on temp7
H=$T/root/sys/class/hwmon
mk $H/hwmon1/name k10temp
mk $H/hwmon3/name nct6799
mk $H/hwmon3/temp1_label SYSTIN
mk $H/hwmon3/temp7_label "SMBUSMASTER 0"
for c in 1 2 4; do
  mk $H/hwmon3/pwm$c 255
  mk $H/hwmon3/pwm${c}_enable 0
  mk $H/hwmon3/pwm${c}_temp_sel 1
  for k in 1 2 3 4 5; do mk $H/hwmon3/pwm${c}_auto_point${k}_temp $((k * 10000)); mk $H/hwmon3/pwm${c}_auto_point${k}_pwm $((k * 50)); done
done
mk $H/hwmon3/fan1_input 0
mk $H/hwmon3/fan2_input 1544
mk $H/hwmon3/fan4_input 1493
# another brand of chip (no curve support here): never touched
mk $H/hwmon4/name it8689
mk $H/hwmon4/pwm1 128
mk $H/hwmon4/pwm1_enable 1
mk $H/hwmon4/fan1_input 900
# an nct chip without a processor input: left alone
mk $H/hwmon5/name nct6798
mk $H/hwmon5/pwm1 255
mk $H/hwmon5/pwm1_enable 0
mk $H/hwmon5/fan1_input 800
lvl() { cat $T/run/level 2>/dev/null || echo none; }
points() { for k in 1 2 3 4 5; do printf '%s/%s ' $(cat $H/hwmon3/pwm$1_auto_point${k}_temp) $(cat $H/hwmon3/pwm$1_auto_point${k}_pwm); done; }
CURVE="25000/89 55000/89 70000/153 80000/255 90000/255 "

check "status while off" "$($HELPER status)" "level: 0 % (Normal)"
$HELPER resume; check "resume while off does nothing" "$(cat $C/policy0/scaling_governor) $(lvl)" "performance none"
for bad in bogus 0 101 -5 5x 0050; do
  $HELPER level $bad 2>/dev/null; check "level $bad refused" "$? $(test -e $T/run/state && echo saved || echo nothing)" "2 nothing"
done

$HELPER save > $T/save.log
check "save changes nothing" "$(cat $C/policy7/scaling_governor) $(cat $H/hwmon3/pwm2_enable) $(lvl)" "performance 0 none"
check "state lines (16 gov + 16 epp + 16 max + 2 amd levels + 1 amd cap + 2 fans x 14)" "$(grep -c "^file" $T/run/state)" 79
check "state mode" "$(stat -c %a $T/run/state)" 644
mk $H/hwmon3/fan1_input 700   # a fan that starts after the save is not in the state

echo "--- 50 %"
$HELPER level 50 > $T/eco.log
check "governor" "$(cat $C/policy7/scaling_governor)" powersave
check "epp" "$(cat $C/policy7/energy_performance_preference)" balance_power
check "max freq halfway to the lowest" "$(cat $C/policy15/scaling_max_freq)" 2937501
check "a lower cap set by the user is kept" "$(cat $C/policy5/scaling_max_freq)" 2000000
check "boost left alone" "$(cat $C/boost)" 1
check "unused AMD GPU low" "$(cat $D/card1/device/power_dpm_force_performance_level)" low
check "AMD GPU with a screen keeps its level" "$(cat $D/card3/device/power_dpm_force_performance_level)" auto
check "AMD power cap halfway from default to minimum" "$(cat $A/power1_cap)" 160000000
check "fan curve mode" "$(cat $H/hwmon3/pwm2_enable) $(cat $H/hwmon3/pwm4_enable)" "5 5"
check "fan curve follows the CPU" "$(cat $H/hwmon3/pwm2_temp_sel)" 7
check "fan curve points" "$(points 4)" "$CURVE"
check "fan not in the saved state untouched" "$(cat $H/hwmon3/pwm1_enable) $(cat $H/hwmon3/pwm1_auto_point1_pwm)" "0 50"
check "other chip untouched" "$(cat $H/hwmon4/pwm1_enable) $(cat $H/hwmon4/pwm1)" "1 128"
check "chip without CPU input untouched" "$(cat $H/hwmon5/pwm1_enable)" 0
check "level file" "$(lvl) $(stat -c %a $T/run/level)" "50 644"
check "status" "$($HELPER status | head -1)" "level: 50 %"
$HELPER save > /dev/null
check "a second save keeps the original values" "$(grep -c 'scaling_governor	performance' $T/run/state)" 16

echo "--- 100 %"
mk $H/hwmon3/pwm2 120   # what the chip shows while it runs the curve
$HELPER level 100 > $T/max.log
check "max freq lowest" "$(cat $C/policy15/scaling_max_freq) $(cat $C/policy5/scaling_max_freq)" "603379 603379"
check "epp power" "$(cat $C/policy7/energy_performance_preference)" power
check "AMD GPU with a screen low" "$(cat $D/card3/device/power_dpm_force_performance_level)" low
check "AMD power cap at its minimum" "$(cat $A/power1_cap)" 100000000
check "fan curve already running is not rewritten" "$(cat $H/hwmon3/pwm2) $(cat $H/hwmon3/pwm2_enable)" "120 5"
check "level file" "$(lvl)" 100

echo "--- 10 %"
$HELPER level 10 > /dev/null
check "10 % values" "$(cat $C/policy15/scaling_max_freq) $(cat $C/policy7/energy_performance_preference) $(cat $C/policy7/scaling_governor)" "4804798 balance_performance powersave"
check "10 % keeps the lower AMD cap the user had" "$(cat $A/power1_cap)" 200000000
check "10 % unused AMD GPU still low" "$(cat $D/card1/device/power_dpm_force_performance_level)" low
for p in 33:balance_performance 34:balance_power 66:balance_power 67:power; do
  $HELPER level ${p%%:*} > /dev/null
  check "epp at ${p%%:*} %" "$(cat $C/policy7/energy_performance_preference)" ${p#*:}
done
echo "--- back to 50 % by its old name"
$HELPER level eco > /dev/null
check "eco = 50 %" "$(cat $C/policy15/scaling_max_freq) $(cat $C/policy7/energy_performance_preference) $(lvl)" "2937501 balance_power 50"
check "AMD level back to the original" "$(cat $D/card3/device/power_dpm_force_performance_level)" auto
check "user cap back" "$(cat $C/policy5/scaling_max_freq)" 2000000

echo "--- resume"
mk $C/policy3/scaling_max_freq 5271622   # forgotten during a suspend
mk $H/hwmon3/pwm4_enable 1               # another tool set the fan to manual
$HELPER resume > $T/resume.log
check "resume applies the current level" "$(cat $C/policy3/scaling_max_freq) $(cat $H/hwmon3/pwm4_enable) $(lvl)" "2937501 5 50"
check "resume rewrites the whole fan curve" "$(points 4)" "$CURVE"

# tampering: a path outside the tree must be ignored on restore
echo "victim" > $T/victim
printf 'file\t%s\tpwned\n' "$T/victim" >> $T/run/state
printf 'file\t%s/sys/../../victim\tpwned\n' "$MAXECO_SYSROOT" >> $T/run/state
echo "--- off"
$HELPER off > $T/off.log
check "governor restored" "$(cat $C/policy7/scaling_governor)" performance
check "epp restored" "$(cat $C/policy7/energy_performance_preference)" performance
check "max restored" "$(cat $C/policy15/scaling_max_freq) $(cat $C/policy5/scaling_max_freq)" "5271622 2000000"
check "amdgpu restored" "$(cat $D/card1/device/power_dpm_force_performance_level) $(cat $D/card3/device/power_dpm_force_performance_level)" "auto auto"
check "AMD power cap restored" "$(cat $A/power1_cap)" 200000000
check "fan mode restored" "$(cat $H/hwmon3/pwm2_enable) $(cat $H/hwmon3/pwm4_enable)" "0 0"
check "fan input restored" "$(cat $H/hwmon3/pwm2_temp_sel)" 1
check "fan points restored" "$(cat $H/hwmon3/pwm2_auto_point1_temp)/$(cat $H/hwmon3/pwm2_auto_point1_pwm) $(cat $H/hwmon3/pwm2_auto_point5_temp)/$(cat $H/hwmon3/pwm2_auto_point5_pwm)" "10000/50 50000/250"
check "outside path untouched" "$(cat $T/victim)" victim
check "state and level removed" "$(test -e $T/run/state && echo yes || echo no) $(lvl)" "no none"
check "off again is harmless" "$($HELPER off)" "MaxEco is not on, nothing to restore"
check "nvidia card untouched" "$(ls $D/card2/device)" vendor

echo "--- MaxEco 1.1 command"
$HELPER on > /dev/null
check "on = 100 %, saving first" "$(cat $C/policy0/scaling_max_freq) $(lvl) $(grep -c 'scaling_governor	performance' $T/run/state)" "603379 100 16"
rm $T/run/level   # state saved by MaxEco 1.1 has no level file
check "no level file counts as 100 %" "$($HELPER status | head -1)" "level: 100 %"
$HELPER off > /dev/null
check "and off restores it" "$(cat $C/policy0/scaling_max_freq) $(cat $C/policy0/scaling_governor)" "5271622 performance"

echo "--- level file of MaxEco 1.3"
$HELPER level 30 > /dev/null; echo max > $T/run/level
check "old name max read as 100" "$($HELPER status | head -1)" "level: 100 %"
$HELPER off > /dev/null

echo "--- CPU driver without an energy preference (acpi-cpufreq)"
S=$T/root2/sys/devices/system/cpu/cpufreq/policy0
mk $S/scaling_available_governors "conservative ondemand userspace powersave performance schedutil"
mk $S/scaling_governor performance
mk $S/cpuinfo_min_freq 800000
mk $S/cpuinfo_max_freq 3600000
mk $S/scaling_max_freq 3600000
R2="env MAXECO_SYSROOT=$T/root2 MAXECO_RUNDIR=$T/run2 $HELPER"
$R2 level 50 > /dev/null
check "below 100 %: schedutil, not powersave (it would pin the lowest clock)" "$(cat $S/scaling_governor) $(cat $S/scaling_max_freq)" "schedutil 2200000"
$R2 level 100 > /dev/null
check "100 %: powersave at the lowest clock" "$(cat $S/scaling_governor) $(cat $S/scaling_max_freq)" "powersave 800000"
$R2 off > /dev/null
check "off: performance again" "$(cat $S/scaling_governor) $(cat $S/scaling_max_freq)" "performance 3600000"
mk $S/scaling_governor ondemand
$R2 level 50 > /dev/null
check "a governor other than performance is kept below 100 %" "$(cat $S/scaling_governor)" ondemand
$R2 off > /dev/null

echo "--- independent profiles"
M=$T/root/sys/class/devfreq/ff00.dmc
mk $M/min_freq 400000000
mk $M/max_freq 0
mk $M/available_frequencies "1200000000 400000000 800000000"
B=$T/root/sys/class/devfreq/ff00.gpu
cp -a "$M" "$B"
N=$T/root/sys/class/nvme/nvme0
mk $N/transport pcie
mk $N/model "Example 1TB"
mk $N/serial SN-A1234
mk $N/device/power/control on
mk $N/device/power/runtime_status active
cp -a "$N" "${N%0}1"
mk ${N%0}1/transport tcp
N2=${N%0}2
cp -a "$N" "$N2"
mk $N2/serial SN-B5678
ID=$($HELPER drives | awk '$2=="nvme0"{print $1}')
ID2=$($HELPER drives | awk '$2=="nvme2"{print $1}')
check "two local drives, distinct identifiers" "$(test -n "$ID" && test -n "$ID2" && test "$ID" != "$ID2" && echo yes)" yes
check "remote NVMe excluded" "$($HELPER drives | wc -l)" 2
check "capabilities" "$($HELPER capabilities | paste -sd ' ')" "1 1 1 1 1"
for bad in c0.0.0.0.0 c0.0.0.1.0 c0.0.0.9999999999999.0 c-1.0.0.0.0 c1.2.3.0 c101.0.0.0.0 c0.00.3.0.1 c0.0.0.2.0 c0.1.1.1.1x; do
  $HELPER level "$bad" 2>/dev/null; check "$bad rejected" "$?" 2
done
$HELPER prepare
$HELPER level c0.80.0.0.0
check "GPU only" "$(cat $A/power1_cap) $(cat $C/policy0/scaling_governor) $(cat $H/hwmon3/pwm2_enable) $(lvl)" "124000000 performance 0 c0.80.0.0.0"
check "GPU snapshot only" "$(grep -c '^file' $T/run/state)" 3
mk $C/policy0/scaling_max_freq 3000000
$HELPER level c100.0.0.0.0
check "CPU only releases GPU" "$(cat $C/policy0/scaling_max_freq) $(cat $A/power1_cap)" "603379 200000000"
mk $A/power1_cap 177000000
$HELPER level c0.0.50.0.0
check "RAM only, latest CPU baseline" "$(cat $M/max_freq) $(cat $B/max_freq) $(cat $C/policy0/scaling_max_freq)" "800000000 0 3000000"
$HELPER level c0.0.100.$ID.0
check "RAM + PCIe only" "$(cat $M/max_freq) $(cat $N/device/power/control) $(cat ${N%0}1/device/power/control)" "400000000 auto on"
mk $M/max_freq 0
$HELPER resume
check "resume custom" "$(cat $M/max_freq) $(lvl)" "400000000 c0.0.100.$ID.0"
$HELPER level c0.0.0.$ID.0
check "second controller left alone" "$(cat $N2/device/power/control)" on
check "NVMe only" "$(cat $M/max_freq) $(cat $N/device/power/control)" "0 auto"
$HELPER level c0.0.0.$ID2.0
check "switching drives restores first" "$(cat $N/device/power/control) $(cat $N2/device/power/control)" "on auto"
mv "$N2" "$T/unplugged"
cp -a "$N" "$N2"
mk $N2/serial SN-C9012
$HELPER resume
check "absent disk not replaced by a different serial" "$? $(cat $N2/device/power/control)" "1 on"
mv "$T/unplugged" "${N%0}3"
mk ${N%0}3/device/power/control on
$HELPER resume
check "renumbered controller follows serial" "$(cat $N2/device/power/control) $(cat ${N%0}3/device/power/control)" "on auto"
$HELPER off
check "off targets the same serial" "$(cat ${N%0}3/device/power/control)" on
mk $N2/serial SN-A1234
$HELPER level c0.0.0.$ID.0
check "ambiguous controller rejected" "$? $(cat $N/device/power/control) $(cat $N2/device/power/control)" "1 on on"
check "off preserves external GPU change" "$(cat $A/power1_cap) $(cat $N/device/power/control)" "177000000 on"
$HELPER level 100
check "global leaves NVMe and DDR alone" "$(cat $M/max_freq) $(cat $N/device/power/control)" "0 on"
$HELPER level c0.0.0.0.1
check "fans only" "$(cat $H/hwmon3/pwm2_enable) $(cat $A/power1_cap) $(cat $C/policy0/scaling_max_freq)" "5 177000000 3000000"
$HELPER off
check "fans restored" "$(cat $H/hwmon3/pwm2_enable)" 0
echo "--- PC Panel"
export MAXECO_SYSTEMCTL="$(dirname "$0")/fake-fand"
unit=$T/run/unit
events=$T/run/events
mode=$H/hwmon3/pwm2_enable
marker=$T/run/pc-panel-fand
: > "$events"
echo active > "$unit"
$HELPER prepare && $HELPER level c80.80.0.0.0 && $HELPER resume && $HELPER off || exit 1
$R2 level 50 && $R2 off || exit 1
$HELPER level c0.0.0.0.1x >/dev/null 2>&1
$HELPER level c0.0.0.123456789012.1 >/dev/null
check "invalid profile, unsupported fans and fans off leave panel alone" "$(cat "$events")" ""
$HELPER level c80.80.0.0.0 && $HELPER level c80.80.0.0.1 || exit 1
check "panel stopped before curve" "$(cat "$unit" "$mode" "$marker" | paste -sd,)" "inactive,5,active"
$HELPER level 50 && $HELPER resume || exit 1
check "same owner across level changes and resume" "$(grep -c ^stop "$events")" 1
echo active > "$unit"
echo 0 > "$mode"
$HELPER resume || exit 1
check "resume reclaims fans if daemon returned" "$(cat "$unit") $(cat "$mode")" "inactive 5"
$HELPER level c80.80.0.0.0 && $HELPER resume && $HELPER off || exit 1
check "restore after chip, once, without going through Off" "$(grep -E '^(stop|start)' "$events" | paste -sd,)" "stop 0,stop 0,start 1"
check "live release" "$(cat "$unit") $(cat "$mode") $(test ! -e "$marker" && echo clean)" "active 0 clean"
for initial in inactive absent; do
    echo "$initial" > "$unit"
    : > "$events"
    $HELPER level 50 && $HELPER resume && $HELPER off || exit 1
    check "panel $initial" "$(cat "$unit") $(grep -Ec '^(stop|start)' "$events")" "$initial 0"
done
echo active > "$unit"
$HELPER level 50 || exit 1
echo absent > "$unit"
$HELPER off || exit 1
check "uninstalled during fan control" "$(cat "$unit") $(test ! -e "$marker" && echo clean)" "absent clean"
echo active > "$unit"
echo 0 > "$mode"
touch "$T/run/fail-stop"
$HELPER level 50
check "failed stop prevents fan writes" "$? $(cat "$mode") $(lvl)" "1 0 none"
rm "$T/run/fail-stop"
$HELPER level 50 || exit 1
touch "$T/run/fail-start"
$HELPER off
check "restart failure keeps recovery marker" "$? $(cat "$mode") $(cat "$marker")" "1 1 active"
rm "$T/run/fail-start"
$HELPER prepare || exit 1
check "prepare retries failed restart" "$(cat "$unit") $(cat "$mode")" "active 0"
$HELPER level 50 && $HELPER off || exit 1
check "global preset to Off" "$(cat "$unit") $(cat "$mode")" "active 0"
unset MAXECO_SYSTEMCTL


echo "--- fake NVML"
cc -shared -fPIC "$(dirname "$0")/fake-nvml.c" -o "$T/libnvidia-ml.so.1" || exit 1
export FAKE_NV_LOG=$T/nv.log
nvtest() { env -u MAXECO_NO_NVML LD_LIBRARY_PATH="$T" "$HELPER" "$@" >/dev/null; }
: > "$FAKE_NV_LOG"
nvtest level c100.0.0.0.0 && nvtest off || exit 1
check "CPU only never opens NVML" "$(cat "$FAKE_NV_LOG")" ""
nvtest level c0.100.0.0.0 || exit 1
check "GPU only applies NVML" "$(paste -sd, "$FAKE_NV_LOG")" "init 0,limit 100000,mem 400,gpu 300"
: > "$FAKE_NV_LOG"
nvtest level c50.0.0.0.0 && nvtest resume && nvtest off || exit 1
check "NVIDIA released just once" "$(paste -sd, "$FAKE_NV_LOG")" "init 0,reset_gpu 0,reset_mem 0,limit 190000"
FAKE_NO_MEM=1 nvtest level c0.100.0.0.0
check "driver refusal reported" "$?" 1
: > "$FAKE_NV_LOG"
nvtest off || exit 1
check "unsupported memory lock never reset" "$(paste -sd, "$FAKE_NV_LOG")" "init 0,reset_gpu 0,limit 190000"

cat $T/save.log $T/eco.log $T/max.log $T/resume.log $T/off.log
exit $fail
