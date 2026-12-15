#!/bin/sh
# S3: THREAD_SPIKE simulator
# Runs threadhog to create 20 threads quickly
# Expected alert: P3 THREAD_SPIKE (MEDIUM)

echo "[S3] Starting thread spike simulator"
echo "[S3] Expected: P3 THREAD_SPIKE alert (MEDIUM)"

# Find threadhog binary
THREADHOG="/data/tmp/qs/threadhog"
if [ ! -x "$THREADHOG" ]; then
    echo "[S3] ERROR: $THREADHOG not found or not executable"
    exit 1
fi

exec "$THREADHOG" --threads 20 --hold-sec 20