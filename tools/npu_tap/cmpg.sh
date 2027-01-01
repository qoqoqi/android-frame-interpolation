. /data/local/tmp/fghvx/libg.sh
rm -rf r; mkdir r; hold 75; sleep 2.5; echo "layer $L"
for k in $1; do sleep 1; lat none$k; echo "none$k $(busy 8)"; for m in ntap gtap nmir gmir; do showg $m$k $m 5.5 -33 0; sleep 2.5; echo "$m$k $(busy 9)"; lat $m$k; waitfor $m$k; done; done; mv o_* l_* r/
