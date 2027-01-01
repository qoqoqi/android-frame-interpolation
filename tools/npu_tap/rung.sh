# <label> <ntap|nmir|gtap|gmir> <s> <delay> <check>; as the shell user, from the root service
T=/data/local/tmp/fghvx; cd $T; umask 022; export CLASSPATH=$T/out.dex MAP=1 WORK=1; P=$(cat $T/pkg)
U=$(pm list packages -U $P | sed 's/.*uid://')
case $2 in ntap) export TAP=$U; [ "$6" ] && export EARLY=1 AFTER=$6;; gtap) export CLASSPATH=$T/gp/live.dex:$T/out.dex FG_TAP=$P;; gmir) export CLASSPATH=$T/g/live.dex:$T/out.dex;; esac
case $2 in n*) app_process / --nice-name=fg_live Out show $T land $3 $4 $5;; gtap) app_process / --nice-name=fg_live Out live $T/gp $3 auto interp-trace;; gmir) app_process / --nice-name=fg_live Out live $T/g $3 auto interp-trace;; esac > $T/o_$1.txt 2>&1
echo "exit $?" >> $T/o_$1.txt; touch $T/done_$1
