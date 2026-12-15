#!/bin/sh
# S5: SPAWN_BURST simulator
# Starts 25 short sleep processes within 3 seconds
# Expected alert: K1 SPAWN_BURST (HIGH) - requires trace path active

echo "[S5] Starting spawn burst simulator (25 processes in ~3s)"
echo "[S5] Expected: K1 SPAWN_BURST alert (HIGH) - requires trace active"

# Launch 25 short sleeps in quick succession
for i in $(seq 1 25); do
    sleep 5 qsentinel_sim_s5_${i}_$$ &
    # Small delay to spread over ~3 seconds
    usleep 120000
done

wait
echo "[S5] Spawn burst complete"