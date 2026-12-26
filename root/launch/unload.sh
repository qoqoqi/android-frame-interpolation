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
calm() {
    prop() { v=$(getprop crashrecovery.$1); [ -n "$v" ] || v=$(getprop sys.$1); echo "$v"; }
    n=$(prop rescue_boot_count); t=$(prop rescue_boot_start); up=$(cut -d. -f1 /proc/uptime)
    [ -n "$t" ] && [ $((up - t / 1000)) -gt 600 ] && n=0
    [ "${n:-0}" -le 1 ] && [ -z "$(prop max_rescue_level_attempted)" ]
}
calm || { echo "Android has counted several restarts: reboot to finish"; exit 3; }
setprop ctl.restart surfaceflinger
