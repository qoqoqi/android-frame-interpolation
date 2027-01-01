# show <label> <tap|mirror|hold> <s> <delay> <check>; started through the root service, goes on as the shell user
T=/data/local/tmp/fghvx; cd $T; umask 022; export CLASSPATH=$T/out.dex MAP=1 WORK=1; [ "$6" ] && export WAY=$6
U=$(pm list packages -U local.fg.sample | sed 's/.*uid://'); [ $2 = tap ] && export TAP=$U
app_process / --nice-name=fg_live Out show $T land $3 $4 $5 > $T/o_$1.txt 2>&1; echo "exit $?" >> $T/o_$1.txt; touch $T/done_$1
