#!/bin/sh
# S2: MEM_GROWTH simulator
# Runs memhog to allocate ~100 MB in steps
# Expected alert: P2 MEM_GROWTH (MEDIUM)

echo "[S2] Starting memory growth simulator"
echo "[S2] Expected: P2 MEM_GROWTH alert (MEDIUM)"

# Find memhog binary
MEMHOG="/data/tmp/qs/memhog"
if [ ! -x "$MEMHOG" ]; then
    echo "[S2] ERROR: $MEMHOG not found or not executable"
    exit 1
fi

exec "$MEMHOG" --max-mb 100 --step-mb 10 --hold-sec 20