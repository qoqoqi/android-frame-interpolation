#!/system/bin/sh
# Run as ROOT by the engine's features (live/java/Tap.java) with the folder of the engine in use: tap.txt, load.txt, boot.txt,
# libfgtap.so and libfgwrap.so are this folder's files under the names an engine file may carry.
#   on <folder>: install and load now. Restarts SurfaceFlinger once, which CLOSES RUNNING APPS. Again after every boot (boot.sh).
#   sync <folder>: another engine is in use: its files count from the next boot on. Never restarts anything.
#   off: not after the next boot any more. What is loaded stays until then and does nothing unless asked.
# What came of it is in `last`: ready, later (Android counted several restarts, so only after the next boot), failed ...
D=/data/local/tmp/fg
umask 022
say() { echo "$1" > $D/last.new && chmod 644 $D/last.new && mv -f $D/last.new $D/last; }
loaded() { grep libfgtap /proc/$(pidof surfaceflinger)/maps | grep -qv deleted; }  # deleted: an older one, its file has been replaced
put() {  # a new file each time: SurfaceFlinger may be running from the old one
    cmp -s "$1" "$D/$2" && return 0
    cp "$1" "$D/$2.new" && chown 0:0 "$D/$2.new" && chmod $3 "$D/$2.new" && mv -f "$D/$2.new" "$D/$2"
}
install() {
    for f in libfgtap.so libfgwrap.so load.txt boot.txt; do [ -f "$1/$f" ] || return 1; done
    # SurfaceFlinger (uid 1000) writes its status and the guard here; nobody else but root may
    mkdir -p $D && chown 1000:1000 $D && chmod 755 $D || return 1
    put "$1/libfgtap.so" libfgtap.so 644 && put "$1/libfgwrap.so" sfwrap 755 && put "$1/load.txt" load.sh 755 && put "$1/boot.txt" boot.sh 755
}
case "$1" in
on)
    install "$2" || { say "failed: files"; exit 1; }
    : > $D/keep
    rm -f $D/fails $D/ended
    loaded && { say ready; exit 0; }
    mkdir $D/try-$(cat /proc/sys/kernel/random/boot_id) 2>/dev/null  # the restart says "boot done" again: not for boot.sh
    say loading
    out=$(sh $D/load.sh 2>&1); r=$?
    if [ $r = 3 ]; then say later; exit 0; fi
    [ $r = 0 ] && sleep 15
    if [ $r = 0 ] && loaded; then say ready; else rm -f $D/keep; say "failed: $(echo "$out" | tail -1)"; fi;;
sync)
    [ -f $D/keep ] && install "$2";;
off)
    rm -f $D/keep $D/last;;
esac
