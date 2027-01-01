. /data/local/tmp/fghvx/lib.sh
L=$(dumpsys SurfaceFlinger --list | grep -E "^RequestedLayerState.($(cat $T/pkg)/android.app.NativeActivity#|SurfaceView.$(cat $T/pkg)/.*BLAST)" | sed 's/^RequestedLayerState.//; s/ parentId.*//' | tail -1)
K=/sys/class/kgsl/kgsl-3d0
showg() { rm -f done_$1; root "sh $T/rung.sh $* </dev/null >/dev/null 2>&1 &"; }
busy() { i=0; : > b.txt; while [ $i -lt $1 ]; do sleep .25; echo "$(cat $K/gpubusy) $(cat $K/gpuclk 2>/dev/null || cat $K/devfreq/cur_freq)" >> b.txt; i=$((i+1)); done; awk '$2>0{s+=$1/$2*$3/1e6;b+=$1/$2;c+=$3/1e6;n++} END{printf "GPU busy %.0f%% clock %.0f MHz, work %.0f MHz\n", 100*b/n, c/n, s/n}' b.txt; }
lat() { dumpsys SurfaceFlinger --latency "$L" > l_$1.txt; }
