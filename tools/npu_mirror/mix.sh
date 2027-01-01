cd /data/local/tmp/fghvx; export CLASSPATH=$PWD/mir.dex
# label mirror(-|p|l|c) npu gpu
mixrun() { input keyevent 224; : > m.txt; : > h.txt; P=""
 [ $2 != - ] && { timeout 20 app_process / Mir $PWD $2 $3 6 0 > m.txt 2>&1 & P="$P $!"; }
 [ $4 = 1 ] && { timeout 20 ./hosthp --spv spv --warmup 10 --repeat 370 --interval-ms 16 c now.bin > h.txt 2>/dev/null & P="$P $!"; }
 sleep 1.2; ./game 4 3000 0 > g.txt; wait $P; echo "$1 | $(cut -d' ' -f2-5 g.txt) | $(grep -o '"gpu_ms":{"median":[0-9.]*' h.txt | cut -d: -f3) | $(grep mirror m.txt | cut -c8-260)"; }
for o in $1; do case $o in 0) mixrun none - 0 0;; p) mixrun packed p 0 0;; c) mixrun linear c 0 0;; P) mixrun packed+GPU p 0 1;; C) mixrun linear+NPU c 1 0;; l) mixrun linear-nocpu l 0 0;; esac; done
