# QSentinel Architecture

## Overview

QSentinel is a behavioral breach tracker for QNX Neutrino RTOS 8.0. It consists of a target-side monitor (`procmon`) and a host-side dashboard/parser (`qs_host.py`).

## Components

### Target Side (`target/`)

| Component | Purpose |
|-----------|---------|
| `procmon.c` | 1-second poll of `/proc`, applies rules P1–P5, writes `latest.json` and `alerts.jsonl` |
| `trace_config.c` | Uses `TraceEvent()` to enable SAT classes (PROCESS, SEC, SYSTEM), starts `tracelogger` daemon |
| `rogue_attach.c` | Simulator S6: registers a resource manager path via `resmgr_attach` |
| `memhog.c` | Simulator S2 helper: allocates memory in steps |
| `threadhog.c` | Simulator S3 helper: creates threads |
| `Makefile` | Builds all binaries with `qcc` |
| `deploy.md` | Deployment instructions |

### Host Side (`host/`)

| Component | Purpose |
|-----------|---------|
| `qs_host.py --watch` | SFTP pull of `latest.json`/`alerts.jsonl` every 2s, terminal output |
| `qs_host.py --trace` | Download `.kev` files, run `traceprinter.exe`, parse to `events.jsonl` |
| `qs_host.py --serve` | HTTP server on port 8765 with dashboard + JSON APIs |
| `dashboard/index.html` | Single-page dashboard: alert feed, process table, counters |

### Simulators (`sim/`)

| Script | Rule | Severity |
|--------|------|----------|
| `s1_new_process.sh` | P1 NEW_PROCESS | MEDIUM |
| `s2_mem_growth.sh` | P2 MEM_GROWTH | MEDIUM |
| `s3_thread_spike.sh` | P3 THREAD_SPIKE | MEDIUM |
| `s4_run_from_tmp.sh` | P4 SUSPECT_PATH | HIGH |
| `s5_spawn_burst.sh` | K1 SPAWN_BURST | HIGH |
| `s6_rogue_path.sh` | K2 ROGUE_PATH | HIGH |

## Data Flow

```
QNX Target                          Host (Windows)
┌─────────────────┐                 ┌──────────────────┐
│ /proc filesystem│                 │                  │
└────────┬────────┘                 │                  │
         │ devctl                   │                  │
         ▼                          │                  │
   ┌─────────────┐                  │                  │
   │   procmon   │──SFTP (2s)──▶   │  qs_host.py      │
   │  (1s poll)  │   latest.json   │  --watch/--serve │
   └──────┬──────┘   alerts.jsonl  │                  │
          │                         └────────┬─────────┘
          │                                  │
          │ trace_config                     │
          ▼                                  │
   ┌─────────────┐                           │
   │ tracelogger │──SFTP (5s)──▶  qs_host.py │
   │  (daemon)   │   trace_N.kev  │  --trace  │
   └─────────────┘                │          │
                                  ▼          ▼
                          ┌──────────────────────┐
                          │  Dashboard (port     │
                          │  8765) / Terminal    │
                          └──────────────────────┘
```

## Shared Contracts

### Process Snapshot (`latest.json`)
```json
{
  "ts": "2026-12-15T10:30:00.000Z",
  "host": "qnx-target",
  "skipped": 0,
  "procs": [
    {
      "pid": 1,
      "ppid": 0,
      "uid": 0,
      "name": "procnto-smp-instr",
      "cmdline": "procnto-smp-instr",
      "nthreads": 17,
      "rss": 12288,
      "as_used": 12288,
      "priv_mem": 0,
      "start_time": 1234567890000000000,
      "threads": [{"tid": 1, "state": 1, "prio": 0, "stksize": 28672}, ...]
    }
  ]
}
```

### Alert (`alerts.jsonl`, one JSON per line)
```json
{
  "ts": "2026-12-15T10:30:00.000Z",
  "id": "2026-12-15T10:30:00.000Z-P1-1234",
  "source": "poll",
  "rule_id": "P1",
  "severity": "MEDIUM",
  "pid": 1234,
  "name": "malicious_proc",
  "detail": "New process not in baseline",
  "evidence": "{\"name\":\"malicious_proc\",\"cmdline\":\"/tmp/evil\",\"uid\":1000}"
}
```

### Trace Event (`events.jsonl`)
```json
{
  "ts_ticks": "1234567890",
  "cpu": 0,
  "class": "PROCESS",
  "event": "PROCCREATE_NAME",
  "fields": {"params": "pid=1234 name=malicious_proc"},
  "raw": "t:1234567890 CPU:0 PROCESS :PROCCREATE_NAME pid=1234 name=malicious_proc"
}
```

## Rule Catalog

### Poll Rules (target)
| ID | Name | Condition | Severity |
|----|------|-----------|----------|
| P1 | NEW_PROCESS | (name, cmdline, uid) not in baseline | MEDIUM |
| P2 | MEM_GROWTH | RSS +50% and +5MB in 10s | MEDIUM |
| P3 | THREAD_SPIKE | Thread count +10 in 5s | MEDIUM |
| P4 | SUSPECT_PATH | cmdline starts with `/tmp` or `/data/tmp` | HIGH |
| P5 | ROOT_NEW | New process with uid=0 not in baseline | HIGH |

### Trace Rules (host)
| ID | Name | Condition | Severity |
|----|------|-----------|----------|
| K1 | SPAWN_BURST | 15+ PROCCREATE_NAME in 5s | HIGH |
| K2 | ROGUE_PATH | PATH_ATTACH to path not in allowlist | HIGH |
| K3 | UNREG_EVENT | Any UNREG_EVENT | LOW |
| K4 | ODD_LIBRARY | MAPNAME (dlopen) from writable path | MEDIUM |
| K5 | PERM_DENIED | ABLE/PERM_TEST showing denial | MEDIUM (disabled) |

## Configuration

### `config/rules.json`
Thresholds and writable-path list for all rules.

### `config/allowlist.json`
Allowed path prefixes for K2 (PATH_ATTACH).

## Deployment

1. Build on host: `cd target && make`
2. Deploy: `scp procmon trace_config rogue_attach memhog threadhog root@target:/data/tmp/qs/`
3. Run: `ssh root@target "/data/tmp/qs/procmon --learn 60"` then `".../procmon --monitor"`
4. Host: `export QS_TARGET_HOST=... QS_TARGET_PASS=... && python host/qs_host.py --serve`

## Verified Environment

- Target: QNX 8.0.0 x86_64 on VMware, instrumented kernel `procnto-smp-instr`
- Host: Windows 10, QNX SDP 8.0, `qcc` (GCC 12.2.0), Python 3.14 + paramiko
- `traceprinter.exe` from SDP host tools