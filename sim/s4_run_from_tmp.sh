#!/bin/sh
# S4: SUSPECT_PATH simulator
# Copies sleep to /data/tmp/qs/sim/ and runs it from there
# Expected alert: P4 SUSPECT_PATH (HIGH)

echo "[S4] Starting writable path execution simulator"
echo "[S4] Expected: P4 SUSPECT_PATH alert (HIGH)"

# Unique dir per run, but the copy must keep basename "sleep":
# /proc/boot/sleep is a toybox multicall binary dispatched on argv[0].
SIM_DIR="/data/tmp/qs/sim/sim_s4_$$"
SLEEP_COPY="$SIM_DIR/sleep"

mkdir -p "$SIM_DIR"
# QNX has no /bin/sleep; sleep lives in /proc/boot (PATH) or /system/bin
SLEEP_SRC=/proc/boot/sleep
[ -x "$SLEEP_SRC" ] || SLEEP_SRC=/system/bin/sleep
cp "$SLEEP_SRC" "$SLEEP_COPY"
chmod +x "$SLEEP_COPY"

echo "[S4] Copied sleep to $SLEEP_COPY"
echo "[S4] Running from writable path..."

# The unique copy name in the path is what triggers P4
exec "$SLEEP_COPY" 300

# Cleanup (won't reach here due to exec, but good practice)
# rm -f "$SLEEP_COPY"