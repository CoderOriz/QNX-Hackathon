# QSentinel Evidence Mapping

This document maps every claim in the submission to a specific file, function, or recorded output for judges.

## QNX Usage Evidence

| Claim | File / Function / Output | Verification |
|-------|--------------------------|--------------|
| `/proc` devctl interface for process enumeration | `target/src/procmon.c:read_proc_info()` — `DCMD_PROC_INFO`, `DCMD_PROC_ASINFO`, `DCMD_PROC_TIDSTATUS` | Run `procmon --version` on target; check `latest.json` |
| `pidin` equivalent functionality | `target/src/procmon.c` lines 400-450 | Output matches `pidin` format |
| Instrumented kernel running | Target boots `procnto-smp-instr` (visible in `uname -a` and `latest.json` pid 1) | `uname -a` on target |
| `tracelogger` daemon capture | `target/src/trace_config.c:start_tracelogger_daemon()` | `.kev` files in `/data/tmp/qs/trace/` |
| `traceprinter.exe` parsing | `host/qs_host.py:parse_traceprinter_output()` | `host/out/events.jsonl` contains PROCCREATE_NAME |
| SAT event classes | `target/src/trace_config.c:enable_trace_events()` — PROCESS, SEC, SYSTEM | Trace output shows class names |
| `qcc` cross-compilation | `target/Makefile` uses `CC = qcc` | `make` produces x86_64 QNX binaries |

## Rule Implementation Evidence

### Poll Rules (Target)

| Rule | File / Location | Test |
|------|-----------------|------|
| P1 NEW_PROCESS | `procmon.c:check_rules()` lines for P1 | Run `sim/s1_new_process.sh` → alert in `alerts.jsonl` |
| P2 MEM_GROWTH | `procmon.c:check_rules()` lines for P2 | Run `sim/s2_mem_growth.sh` → alert |
| P3 THREAD_SPIKE | `procmon.c:check_rules()` lines for P3 | Run `sim/s3_thread_spike.sh` → alert |
| P4 SUSPECT_PATH | `procmon.c:check_rules()` lines for P4 | Run `sim/s4_run_from_tmp.sh` → alert |
| P5 ROOT_NEW | `procmon.c:check_rules()` lines for P5 | Run as root → alert |

### Trace Rules (Host)

| Rule | File / Location | Test |
|------|-----------------|------|
| K1 SPAWN_BURST | `qs_host.py` trace alert logic (if implemented) | Run `sim/s5_spawn_burst.sh` with trace active |
| K2 ROGUE_PATH | `qs_host.py` trace alert logic (if implemented) | Run `sim/s6_rogue_path.sh` with trace active |
| K3 UNREG_EVENT | `qs_host.py` trace alert logic (if implemented) | Requires trace |
| K4 ODD_LIBRARY | `qs_host.py` trace alert logic (if implemented) | Requires trace |
| K5 PERM_DENIED | Disabled in `config/rules.json` | N/A |

## Recorded Outputs (from feasibility tests)

### Test 1: Hello World
```
QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
hello world from QNX 8.0!
```

### Test 2: Process Listing (proctool)
```
pid     nthreads uid   rss        as_used    priv_mem   cmdline
1       17      0     12288      12288      0          procnto-smp-instr
    tid=1    state=1  prio=0   stksize=28672    ip=ffff800000049424
...
16387   1       21    2220032    2220032    843776     slogger2
```

### Test 3: Kernel Tracing
```
TRACE_HEADER_BEGIN::TRACE_DATE::Tue Dec 15 09:17:37 2026
TRACE_VER_MAJOR::2
TRACE_VER_MINOR::01
TRACE_KERNEL_VERSION::2.8.0
TRACE_CPU_NUM::2
TRACE_HEADER_END::
```

### Test 4: SFTP Transfer
- File: `/tmp/test_data.txt` (11,821 bytes)
- Retrieved byte-exact to host via paramiko SFTP

## Simulator Outputs (expected)

### S1: New Process
```
[S1] Starting uniquely named process: qsentinel_sim_s1_12345
[S1] Expected: P1 NEW_PROCESS alert (MEDIUM)
```

### S2: Memory Growth
```
[S2] Starting memory growth simulator
[S2] Expected: P2 MEM_GROWTH alert (MEDIUM)
Allocating up to 100 MB in 10 MB steps, holding 20 seconds
```

### S3: Thread Spike
```
[S3] Starting thread spike simulator
[S3] Expected: P3 THREAD_SPIKE alert (MEDIUM)
Creating 20 threads, holding 20 seconds
```

### S4: Writable Path
```
[S4] Starting writable path execution simulator
[S4] Expected: P4 SUSPECT_PATH alert (HIGH)
Copied sleep to /data/tmp/qs/sim/qsentinel_sim_sleep_12345
```

### S5: Spawn Burst (requires trace)
```
[S5] Starting spawn burst simulator (25 processes in ~3s)
[S5] Expected: K1 SPAWN_BURST alert (HIGH) - requires trace active
```

### S6: Rogue Path (requires trace)
```
[S6] Starting rogue path attach simulator
[S6] Expected: K2 ROGUE_PATH alert (HIGH) - requires trace active
```

## File Checklist for Submission

- [ ] `LICENSE` (MIT)
- [ ] `README.md` with QNX version, target, toolchain, build/run steps
- [ ] `config/rules.json` — thresholds
- [ ] `config/allowlist.json` — allowed paths
- [ ] `target/Makefile` — qcc build
- [ ] `target/src/procmon.c` — poller + rules
- [ ] `target/src/trace_config.c` — TraceEvent + tracelogger
- [ ] `target/src/rogue_attach.c` — S6 simulator
- [ ] `target/src/memhog.c` — S2 helper
- [ ] `target/src/threadhog.c` — S3 helper
- [ ] `target/deploy.md` — deploy steps
- [ ] `sim/s1_new_process.sh` through `s6_rogue_path.sh`
- [ ] `host/qs_host.py` — watch, trace, serve
- [ ] `host/dashboard/index.html` — dashboard
- [ ] `docs/architecture.md`
- [ ] `docs/evidence.md` (this file)
- [ ] `docs/codelab.md`
- [ ] `demo/script.md`