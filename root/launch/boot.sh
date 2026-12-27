#!/system/bin/sh
# Run as ROOT by the app when Android says the boot is done (app/src/Vendor.java). Loads the tap again after a reboot.
# Restarting SurfaceFlinger restarts the whole framework, which then says "boot done" once more: only the first of a boot counts.
# A boot that did not live for 60 s after the load is a failed one. After two in a row this switches itself off.
# One that the user ended (a reboot from the menu or adb) says nothing about us and is not counted, but five of those in a row are
# enough too: a screen that stays black is also left that way.
#   keep: the user wants it   try-<boot id>: this boot had its try   fails: loads not yet known to be good   ended: those the user ended
#   last: how it stands, for the app (tap.sh)   boot.log: what happened
D=/data/local/tmp/fg
umask 022  # the log is for the diagnostics
[ -f $D/keep ] || exit 0
id=$(cat /proc/sys/kernel/random/boot_id)
mkdir $D/try-$id 2>/dev/null || exit 0  # at once: the app and its beta may both ask
for o in $D/try-*; do [ "$o" = "$D/try-$id" ] || rmdir "$o"; done
last() { echo "$1" > $D/last.new && chmod 644 $D/last.new && mv -f $D/last.new $D/last; }
say() { echo "$(date '+%m-%d %H:%M:%S') up $(cut -d. -f1 /proc/uptime)s: $1" >> $D/boot.log; }
[ "$(stat -c %s $D/boot.log 2>/dev/null || echo 0)" -gt 20000 ] && rm $D/boot.log
case "$(getprop ro.boot.bootreason)" in *rescueparty*)
    rm -f $D/keep $D/fails $D/ended
    say "Android rescued the last boot: switched off"
    last "failed: rescued"
    exit 0;;
esac
n=$(cat $D/fails 2>/dev/null || echo 0); e=$(cat $D/ended 2>/dev/null || echo 0)
case "$(getprop sys.boot.reason)" in reboot,shell|reboot,userrequested*|shutdown,userrequested*)
    [ "$n" -gt 0 ] && { n=$((n - 1)); e=$((e + 1)); echo $e > $D/ended; };;
esac
if [ "$n" -ge 2 ] || [ "$e" -ge 5 ]; then
    rm -f $D/keep $D/fails $D/ended
    say "boots did not last ($n failed, $e ended by the user): switched off"
    last "failed: boots"
    exit 0
fi
echo $((n + 1)) > $D/fails
sync
grep -q libfgtap /proc/$(pidof surfaceflinger)/maps && was=yes || was=no
last loading
out=$(sh $D/load.sh 2>&1); r=$?
say "tap there after the reboot: $was; loading: $(echo "$out" | tr '\n' ' ')"
[ $r = 3 ] && last later
[ $r = 0 ] && sleep 15 && grep -q libfgtap /proc/$(pidof surfaceflinger)/maps && last ready
sleep 45
rm -f $D/fails $D/ended
if grep -q libfgtap /proc/$(pidof surfaceflinger)/maps; then say "tap on"; else say "tap off (SurfaceFlinger runs without it)"; [ $r = 3 ] || last "failed: gone"; fi
# Steps left from earlier boots (see left() in load.sh) would keep us away for good. Android forgets them after an hour without a
# new one, but looks only when its framework starts. So do the same here: an hour up and no step in this boot.
if sh $D/load.sh left; then
    say "Android still counts earlier restarts: forgotten after an hour without trouble"
    while [ "$(cut -d. -f1 /proc/uptime)" -lt 3900 ]; do sleep 300; done
    if [ -z "$(getprop crashrecovery.max_rescue_level_attempted)$(getprop sys.max_rescue_level_attempted)" ]; then
        rm -f /metadata/watchdog/mitigation_count.txt && say "forgotten"
    else
        say "Android took a step in this boot: kept"
    fi
fi
