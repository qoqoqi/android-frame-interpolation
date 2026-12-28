#!/system/bin/sh
# Active SKULL game, 1920x1080, battery full. Display trial resumes SKULL after creating its overlay.
set -eu
tag=$1
case "$tag" in *[!a-zA-Z0-9]*|"") exit 2 ;; esac
L=/sdcard/Skull/log/azahar_log.txt
S=/sys/class/power_supply
layer=$(dumpsys SurfaceFlinger | sed -n 's/.*Output Layer [^(]*(\([^ ]* SurfaceView\[org.skull.rf\/org.skull.nano.PlayActivity\](BLAST)#[0-9]*\)).*/\1/p' | head -1)
test -n "$layer"
log=$tag.txt
case "$tag" in
 g*) SR_TIMING=1 CLASSPATH="$PWD/live.dex" app_process / Direct 120 > "$tag.csv" & pid=$! ;;
 h*) SR_TIMING=1 CLASSPATH="$PWD/live.dex" app_process / Direct 60 > "$tag.csv" & pid=$! ;;
 f*) SR_TIMING=1 CLASSPATH="$PWD/live.dex" app_process / Scene aa120 480 > "$tag.csv" & pid=$! ;;
 e*) SR_TIMING=1 CLASSPATH="$PWD/live.dex" app_process / Scene aa 480 > "$tag.csv" & pid=$! ;;
 d*) SR_TIMING=1 CLASSPATH="$PWD/live.dex" app_process / Scene display 240 > "$tag.csv" & pid=$! ;;
 n*) SR_TIMING=1 CLASSPATH="$PWD/live.dex" app_process / Scene bench 240 > "$tag.csv" & pid=$! ;;
esac
sleep 3
case "$tag" in
 [defgh]*) am start -n org.skull.rf/org.skull.nano.MainActivity; sleep 2 ;;
esac
case "$tag" in
 [defgh]*) layer=$(dumpsys SurfaceFlinger --list | grep -o "\[BBQ\] SR4Demo#[0-9]*#[0-9]*" | head -1)
     test -n "$layer" || { wait "$pid"; exit 1; } ;;
esac
gpu() { grep 'Host GPU' "$L" | tail -1; }
gpu > "$log"
# Accumulate recent present timestamps; deduplicate overlapping snapshots on host.
for i in $(seq 1 48); do
  read -r t rest </proc/uptime
  read -r ua < "$S/usb/current_now"
  read -r uv < "$S/usb/voltage_now"
  read -r ba < "$S/battery/current_now"
  read -r bv < "$S/battery/voltage_now"
  echo "P $t $ua $uv $ba $bv" >> "$log"
  if [ $((i%2)) = 0 ]; then
    dumpsys SurfaceFlinger --latency "$layer" | awk 'NF==3 {print "T",$2}' >> "$log"
  fi
  sleep .25
done
grep 'Host GPU' "$L" | tail -5 >> "$log"
if [ -n "${pid:-}" ]; then
  wait "$pid"
  grep SCENE "$tag.csv"
fi
tail -1 "$log"
