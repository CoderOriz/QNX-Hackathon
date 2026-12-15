# Target Deployment Steps

## Prerequisites
- QNX SDP 8.0 environment sourced on host (`qcc` in PATH)
- SSH/SFTP access to QNX target (e.g. `root@192.168.2.128` — password via `QS_TARGET_PASS`, never committed)
- Target running instrumented kernel `procnto-smp-instr`

## Build on Host
```bash
cd P:/QNXSDP/QNX-Hackathon/target
make clean all
# Produces: procmon, trace_config, rogue_attach, memhog, threadhog
```

## Deploy to Target
```bash
# Set target variables
TARGET_HOST=192.168.2.128
TARGET_USER=root
TARGET_PASS=root
TARGET_DIR=/data/tmp/qs

# Create directories on target
ssh ${TARGET_USER}@${TARGET_HOST} "mkdir -p ${TARGET_DIR}/trace ${TARGET_DIR}/sim"

# Copy binaries
scp procmon trace_config rogue_attach memhog threadhog ${TARGET_USER}@${TARGET_HOST}:${TARGET_DIR}/

# Copy config
scp ../config/rules.json ${TARGET_USER}@${TARGET_HOST}:${TARGET_DIR}/

# Make executable
ssh ${TARGET_USER}@${TARGET_HOST} "chmod +x ${TARGET_DIR}/procmon ${TARGET_DIR}/trace_config ${TARGET_DIR}/rogue_attach ${TARGET_DIR}/memhog ${TARGET_DIR}/threadhog"

# Copy simulators
scp ../sim/*.sh ${TARGET_USER}@${TARGET_HOST}:${TARGET_DIR}/sim/
ssh ${TARGET_USER}@${TARGET_HOST} "chmod +x ${TARGET_DIR}/sim/*.sh"
```

## Verify Deployment
```bash
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/procmon --version"
# Should print: QSentinel procmon version 1.0.0
```

## Run procmon
```bash
# Learn mode (60 seconds baseline)
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/procmon --learn 60"

# Monitor mode (uses baseline.json)
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/procmon --monitor"
```

## Run Simulators (on target)
```bash
# Each simulator prints what it does and cleans up on exit
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/sim/s1_new_process.sh"
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/sim/s2_mem_growth.sh"
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/sim/s3_thread_spike.sh"
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/sim/s4_run_from_tmp.sh"
```

## Trace Path (if T2-0 works)
```bash
# On target: start trace_config (sets up trace classes, starts tracelogger daemon)
ssh ${TARGET_USER}@${TARGET_HOST} "/data/tmp/qs/trace_config"

# On host: pull trace files and parse
python host/qs_host.py --trace
```