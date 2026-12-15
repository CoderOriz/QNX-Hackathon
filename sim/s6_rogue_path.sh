#!/bin/sh
# S6: ROGUE_PATH simulator
# Runs rogue_attach to register a path not in allowlist
# Expected alert: K2 ROGUE_PATH (HIGH) - requires trace path active

echo "[S6] Starting rogue path attach simulator"
echo "[S6] Expected: K2 ROGUE_PATH alert (HIGH) - requires trace active"

ROGUE_ATTACH="/data/tmp/qs/rogue_attach"
if [ ! -x "$ROGUE_ATTACH" ]; then
    echo "[S6] ERROR: $ROGUE_ATTACH not found or not executable"
    exit 1
fi

# Register a path not in allowlist (e.g., /dev/qs_rogue)
exec "$ROGUE_ATTACH" --path /dev/qs_rogue --duration 10