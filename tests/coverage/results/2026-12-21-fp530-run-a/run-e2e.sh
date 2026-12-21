#!/bin/bash
# End-to-end coverage stage on this box. Usage: sudo bash run-e2e.sh try|a|b
#   try  one case (C02), not counted: checks that the harness works here
#   a    every case except C15-C17, and the command sweep (one monitor)
#   b    C15-C17 (two monitors)
# It restarts cuems-videocomposer many times and rewrites /etc/cuems/display.conf, then restores both
# (tests/coverage/bench.py; a systemd timer also restores after 3 hours).
set -uo pipefail
W=/var/lib/cuems-coverage
SRC=$W/src
BUILD=$SRC/build-cov
PY=/usr/lib/cuems/bin/python3.11

[ "$(id -u)" = 0 ] || { echo "run it with sudo"; exit 1; }
[ ! -e /tmp/cuems.show.lock ] || { echo "a project is loaded (/tmp/cuems.show.lock): not running"; exit 1; }
case ${1:-} in
    try) args=(--only c02 --no-sweep) ;;
    a)   args=(--only c01 c02 c04 c05 c06 c07 c08 c09 c10 c11 c12 c13 c14 c18 c19 c20 c21) ;;
    b)   [ "$(cat /sys/class/drm/card*-*/status | grep -cx connected)" -ge 2 ] || { echo "part b needs two monitors"; exit 1; }
         args=(--only c15 c16 c17 --no-sweep) ;;
    *)   echo "usage: sudo bash run-e2e.sh try|a|b"; exit 1 ;;
esac
R=$W/results/$1
[ "$1" != try ] || rm -rf "$R"
[ ! -e "$R" ] || { echo "$R exists: the results of an earlier run are kept, not overwritten"; exit 1; }
mkdir -p "$R"
find "$BUILD" -name '*.gcda' -delete
systemctl reset-failed cuems-coverage-restore.service 2>/dev/null

PYTHONDONTWRITEBYTECODE=1 COV_WORK=$W "$PY" "$SRC/tests/coverage/run_e2e.py" --yes \
    --binary "$BUILD/cuems-videocomposer" --results "$R" "${args[@]}" 2>&1 | tee -i "$R/e2e.log"
rc=${PIPESTATUS[0]}

(cd "$BUILD" && find . -name '*.gcda' | tar -cf "$R/gcda.tar" -T -)
chmod -R a+rX "$R"
systemctl restart cuems-node-engine    # it does not notice that the compositor was restarted
echo "---"
echo "driver exit $rc; counter files: $(tar -tf "$R/gcda.tar" | wc -l)"
for s in cuems-videocomposer cuems-node-engine cuems-controller-engine; do
    echo "$s: $(systemctl is-active "$s")"
done
echo "compositor binary now: $(readlink "/proc/$(systemctl show -p MainPID --value cuems-videocomposer)/exe")"
