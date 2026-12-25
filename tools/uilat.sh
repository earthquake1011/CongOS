#!/bin/sh
# Responsiveness under attack. Runs the probe as the UI would run; fails if it is ever more than LIMIT microseconds late.
cd "$(dirname "$0")/.." && T=${T:-45} SMP=${SMP:-4} MEM=${MEM:-2G} tools/vmrun.sh "exec uilat ${LIMIT:-8000} full" | grep -E 'us  |UILAT|PANIC|FINISH|memory|killed'
