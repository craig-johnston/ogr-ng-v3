#!/bin/bash
# usage: h200_sweep.sh <plan.csv> <rounds> <out.txt> <arm>...   arms: h0 = host split (v3.2 path, pool 32, quota 2048), h1 = device head (group 2048, quota 262144), h1q<Q>g<G>
cd <host>/bench/ogr_r3/lab
C=<host>/bench/ogr_r3/cache_v31
plan=$1; rounds=$2; out=$3; shift 3
arms=("$@"); na=${#arms[@]}
mans=($(tail -n +2 $plan | cut -d, -f1))
guard() {
  local apps u load
  apps=$(nvidia-smi --query-compute-apps=pid --format=csv,noheader | wc -l)
  u=$(nvidia-smi --query-gpu=utilization.gpu --format=csv,noheader,nounits | head -1)
  load=$(cut -d' ' -f1 /proc/loadavg)
  if [ "$apps" -gt 0 ] || [ "$u" -gt 40 ] || [ "$(echo "$load > 4" | bc)" = 1 ]; then echo "REFUSED apps=$apps util=$u load=$load" >> $out.guard; return 1; fi
  return 0
}
for ((r=0; r<rounds; r++)); do
  for ((m=0; m<${#mans[@]}; m++)); do
    for ((i=0; i<na; i++)); do
      a=${arms[$(( (i+r+m) % na ))]}
      ok=1; for try in 1 2 3 4 5 6; do sleep 2; if guard; then ok=0; break; fi; sleep 15; done
      [ $ok = 0 ] || { echo "REFUSED round=$r manifest=${mans[$m]} arm=$a" >> $out; exit 3; }
      t0=$(date -u +%FT%T)
      case $a in
        h0) env OGR_DEV_HEAD=0 nice -n 19 ionice -c3 ../gpr ${mans[$m]} --quota 2048 --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        h1) env OGR_DEV_HEAD=1 OGR_DEV_GROUP=2048 nice -n 19 ionice -c3 ../gpr ${mans[$m]} --quota 262144 --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        gdx*) env OGR_DEV_GROUP=2048 nice -n 19 ionice -c3 ../$a ${mans[$m]} --quota 262144 --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        k*g*) q=${a#k}; q=${q%%g*}; g=${a##*g}; env OGR_DEV_HEAD=1 OGR_DEV_GROUP=$g nice -n 19 ionice -c3 ../gpr8k ${mans[$m]} --quota $q --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        f33) env OGR_DEV_GROUP=2048 nice -n 19 ionice -c3 ../gp33 ${mans[$m]} --quota 262144 --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        m2) env OGR_DEV_HEAD=1 OGR_DEV_GROUP=2048 nice -n 19 ionice -c3 ../gpr1m2 ${mans[$m]} --quota 262144 --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        m1|m4) exe=gpr1m; [ $a = m4 ] && exe=gpr4m; env OGR_DEV_HEAD=1 OGR_DEV_GROUP=2048 nice -n 19 ionice -c3 ../$exe ${mans[$m]} --quota 262144 --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
        h1q*g*) q=${a#h1q}; q=${q%%g*}; g=${a##*g}; env OGR_DEV_HEAD=1 OGR_DEV_GROUP=$g nice -n 19 ionice -c3 ../gpr ${mans[$m]} --quota $q --pool 32 --reps 1 --label $a --cache $C > .o.txt 2>&1 ;;
      esac
      echo "round=$r manifest=${mans[$m]} arm=$a t0=$t0 $(grep RESULT .o.txt | tr '\n' ' ')" >> $out
    done
  done
done
echo finished >> $out.done
