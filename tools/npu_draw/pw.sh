cd /data/local/tmp/fghvx
run() { # label gpu-plan dsp-corner game-k period seconds
 : > g.txt; : > d.txt; : > e.txt; : > h.txt; P=""
 if [ $2 != none ]; then timeout 20 ./hosthp --spv spv --warmup 10 --repeat $(($6*62)) --interval-ms 16 c $2.bin > h.txt 2> e.txt & P="$P $!"; fi
 if [ $3 != none ]; then timeout 20 ./bench . time 7 6 3 $3 62 $6 > d.txt & P="$P $!"; fi
 if [ $4 != 0 ]; then timeout 20 ./game $6 $4 $5 > g.txt & P="$P $!"; fi
 w=$(./pwr 1.2 $(($6-2))); [ -n "$P" ] && wait $P; echo "$1 | $w | $(cut -d' ' -f2-5 g.txt) | $(grep -o '"gpu_ms":{"median":[0-9.]*' h.txt | cut -d: -f3) | $(cut -d: -f2- d.txt | cut -c8-100)"; }
