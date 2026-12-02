#!/bin/bash
# Copy of ~/otbr-build/run_build.sh on the Raspberry Pi (F3, MASTER §15.12).
# Builds OTBR one job at a time and logs RAM every 30 s. Run it ON THE PI,
# detached from SSH, after configuring ~/otbr-build with the cmake line of §15.12:
#   cd ~/otbr-build && setsid nohup ./run_build.sh > /dev/null 2>&1 < /dev/null &
# To put it there from Ubuntu WSL:
#   scp tools/otbr_run_build.sh apisens-pi:otbr-build/run_build.sh
# ninja continues where it stopped, so re-running after a power cut does not start over.
cd ~/otbr-build
( while true; do echo "$(date +%T) mem_usada=$(free -m | awk '/Mem/{print $3}')MiB disponible=$(free -m | awk '/Mem/{print $7}')MiB swap_usada=$(free -m | awk '/Swap/{print $3}')MiB"; sleep 30; done ) > ram.log &
RP=$!
START=$(date +%s)
echo "inicio $(date '+%F %T')" > build.log
ninja -j1 otbr-agent ot-ctl >> build.log 2>&1
RC=$?
echo "fin $(date '+%F %T') rc=$RC duracion=$(( ($(date +%s) - START) / 60 )) min" >> build.log
kill $RP
