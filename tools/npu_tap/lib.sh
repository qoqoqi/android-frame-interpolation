T=/data/local/tmp/fghvx; cd $T
root() { CLASSPATH=/data/local/tmp/fgrootrun.dex app_process / RootRun "$1" > /dev/null; }
show() { rm -f done_$1; root "sh $T/run.sh $* </dev/null >/dev/null 2>&1 &"; }
waitfor() { i=0; while [ ! -f done_$1 ] && [ $i -lt 120 ]; do sleep .25; i=$((i+1)); done; [ -f done_$1 ] || echo "no end of $1"; }
hold() { CLASSPATH=$T/out.dex app_process / --nice-name=fg_live Out hold $1 > /dev/null 2>&1 & }
