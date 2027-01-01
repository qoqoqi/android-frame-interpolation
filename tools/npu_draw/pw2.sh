cd /data/local/tmp/fghvx
# label gpu-plan(now|none) pair(or none) game-k seconds
run2() { : > g.txt; : > d.txt; : > h.txt; P=""
 if [ $2 != none ]; then timeout 20 ./hosthp --spv spv --warmup 10 --repeat $(($5*62)) --interval-ms 16 c $2.bin > h.txt 2>/dev/null & P="$P $!"; fi
 if [ $3 != none ]; then timeout 20 ./bench . ftime $3 6 3 0x707 62 $5 > d.txt & P="$P $!"; fi
 if [ $4 != 0 ]; then timeout 20 ./game $5 $4 0 > g.txt & P="$P $!"; fi
 [ -n "$P" ] && wait $P; echo "$1 | $(cut -d' ' -f2-5 g.txt) | $(grep -o '"gpu_ms":{"median":[0-9.]*' h.txt | cut -d: -f3) | $(cut -d: -f2- d.txt | cut -c1-260)"; }
