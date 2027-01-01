. /data/local/tmp/fghvx/libg.sh
rm -rf r o_* l_*; mkdir r; hold 55; sleep 2.5; echo "layer $L"
for k in $1; do screencap -p r/s$k.png; sleep 2.2; lat none$k; echo "none$k $(busy 6)"; for m in ntap etap gtap; do case $m in etap) showg $m$k ntap 5.5 -33 0 3;; *) showg $m$k $m 5.5 -33 0;; esac; sleep 2.5; lat $m$k; echo "$m$k $(busy 8)"; waitfor $m$k; done; done
sleep 1; mv o_* l_* r/
