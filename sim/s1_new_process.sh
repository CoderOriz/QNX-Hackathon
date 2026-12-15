#!/bin/sh
# S1: NEW_PROCESS simulator
# Runs sleep from a unique per-run directory (name+cmdline not in baseline)
# Expected alert: P1 NEW_PROCESS (MEDIUM)
#
# Note: /proc/boot/sleep is a toybox multicall binary - it dispatches on
# argv[0] basename, so the copy MUST keep the basename "sleep".

SIM_DIR="/data/tmp/qs/sim/sim_s1_$$"
SLEEP_COPY="$SIM_DIR/sleep"

echo "[S1] Starting uniquely named process from $SIM_DIR"
echo "[S1] Expected: P1 NEW_PROCESS alert (MEDIUM)"

SLEEP_SRC=/proc/boot/sleep
[ -x "$SLEEP_SRC" ] || SLEEP_SRC=/system/bin/sleep

mkdir -p "$SIM_DIR"
cp "$SLEEP_SRC" "$SLEEP_COPY"
chmod +x "$SLEEP_COPY"

exec "$SLEEP_COPY" 300
