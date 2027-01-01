# vs <label> <gpu|npu> <seconds> <game 0|1>: same feed, mirror, layer; raw output kept in o_<label>.txt
vs() { input keyevent 224; if [ $2 = gpu ]; then app_process / Live $PWD/g $3 > o_$1.txt 2>&1 & else app_process / Out show $PWD land $3 ${D:-30} 0 > o_$1.txt 2>&1 & fi; S=$!; sleep 0.7; app_process / Out feed $PWD $3 > f.txt 2>&1 & FE=$!; if [ $4 = 1 ]; then sleep 1; echo "$1 $(./game 3.5 3000 0 | cut -d' ' -f2-5)"; fi; wait $S $FE; }
bare() { echo "none $(./game 3.5 3000 0 | cut -d' ' -f2-5)"; }
