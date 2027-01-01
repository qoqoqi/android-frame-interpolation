. /data/local/tmp/fghvx/lib.sh
g() { echo "$1 $(./game 3 3000 0 | cut -d' ' -f2-5)"; }
rm -rf r; mkdir r; hold 62; sleep 2; go() { am force-stop local.fg.sample; am start -n local.fg.sample/.Main --ei work $1 > /dev/null; sleep 1.5; }
go 0; for k in 1 2 3; do show light$k tap 7 -33 0; waitfor light$k; done
go 35; for k in 1; do show heavy$k tap 6 -33 0; waitfor heavy$k; done
go 0; g bare; for k in 1 2; do show load$k tap 5 -33 0; sleep 1.8; g load$k; waitfor load$k; done; g bare
am force-stop local.fg.sample; input keyevent 3; for f in o_*.txt; do echo "$f: $(grep -E '^margin' $f) $(grep -o 'late .*not shown [0-9]*' $f) $(grep -o 'NPU err [0-9]*' $f)"; done; mv o_*.txt r/
