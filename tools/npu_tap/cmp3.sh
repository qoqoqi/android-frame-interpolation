. /data/local/tmp/fghvx/lib.sh
logcat -c -b main 2>/dev/null; rm -rf r; mkdir r; hold 56; sleep 2
for k in $1; do for w in 0 35; do am force-stop local.fg.sample; am start -n local.fg.sample/.Main --ei work $w > /dev/null; sleep 1.5; [ $w = 0 ] && L=-33 || L=-34; for m in tap mirror; do show $m$w$k $m 4.2 $L 0; waitfor $m$w$k; done; done; done
am force-stop local.fg.sample; input keyevent 3; for f in o_*.txt; do echo "$f: $(grep -E '^pace|^margin' $f | tr '\n' ' ') $(grep -o 'late .*not shown [0-9]*' $f) $(grep -o 'NPU err [0-9]*' $f)"; done; mv o_*.txt r/
