#!/system/bin/sh
# Run as ROOT. Removes our wrapper (only ours) and then restarts SurfaceFlinger, so that it runs as before load.sh.
# Closes apps and blinks the screen.
D=/data/local/tmp/fg
SF=/system/bin/surfaceflinger
ours() { awk -v t=$SF '$5==t {r=$4} END {exit r !~ /\/local\/tmp\/fg\/sfwrap$/}' /proc/self/mountinfo; }
rm -f $D/arm
n=0; while ours && [ $n -lt 8 ]; do umount $SF || break; n=$((n+1)); done
echo "unmounted $n"
ours && { echo "still mounted: reboot to restore"; exit 1; }
rm -f $D/started
# Android counts starts of its framework, and every restart of SurfaceFlinger is one. Five within ten minutes look like a broken
# system to it (RescueParty): it resets settings, reboots, and at the last level offers to erase the device. Happened on an Odin3
# after many tests (2026-12-26). So no restart when it already counts two, or did something since the last boot.
# The steps Android took are kept in a file, across reboots and without an end. While one is left there, the second start of the
# framework in a boot is enough for the next step, and our restart is that second start: one step per boot, up to erasing the device
# (Odin3 Portal, 2026-12-26). Android 15 writes a Java map of numbers, 13 the bare number.
KEPT=/metadata/watchdog/mitigation_count.txt
left() {
    [ -s $KEPT ] || return 1
    case "$(od -An -v -tx1 $KEPT | tr '\n' ' ' | tr -s ' ')" in
    " ac ed "*) od -An -v -tx1 $KEPT | tr '\n' ' ' | tr -s ' ' | grep -qE '(78 70|71 00 7e 00 ..) 00 00 00 (0[1-9]|[1-9a-f].)';;
    *) [ "$(head -c 8 $KEPT)" != 0 ];;
    esac
}
calm() {
    prop() { v=$(getprop crashrecovery.$1); [ -n "$v" ] || v=$(getprop sys.$1); echo "$v"; }
    n=$(prop rescue_boot_count); t=$(prop rescue_boot_start); up=$(cut -d. -f1 /proc/uptime)
    [ -n "$t" ] && [ $((up - t / 1000)) -gt 600 ] && n=0
    [ "${n:-0}" -le 1 ] && [ -z "$(prop max_rescue_level_attempted)" ] && ! left
}
# This restart is meant, not a crash, so Android shall not count it: back to 0, and the start that follows is number 1 like that of
# any boot. calm() let us through, so nothing is lost but the count of this boot's own start; real crashes count as ever.
planned() { for p in crashrecovery sys; do [ -z "$(getprop $p.rescue_boot_count)" ] || setprop $p.rescue_boot_count 0; done; }
calm || { echo "Android has counted several restarts: reboot to finish"; exit 3; }
planned
setprop ctl.restart surfaceflinger
