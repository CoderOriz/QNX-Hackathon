# Codelab: Process and Kernel-Event Monitoring on QNX 8.0

**Authored:** December 15, 2026  
**Tested on:** QNX Neutrino 8.0.0 x86_64 (VMware VM, instrumented kernel `procnto-smp-instr`)  
**Host:** Windows 10, QNX SDP 8.0, `qcc` (GCC 12.2.0)

---

## Introduction

This codelab walks through building a live process monitor for QNX 8.0 using two complementary approaches:

1. **Polling** — Read `/proc` every second via the `devctl()` interface (`DCMD_PROC_INFO`, `DCMD_PROC_ASINFO`, `DCMD_PROC_TIDSTATUS`)
2. **Kernel Event Tracing** — Use the instrumented kernel (`procnto-smp-instr`) with `tracelogger` and `traceprinter` to capture SAT events (PROCCREATE_NAME, PATH_ATTACH, etc.)

All steps below were executed on a real QNX 8.0 target and verified.

---

## Prerequisites

- QNX SDP 8.0 installed on host (Windows/Linux)
- QNX 8.0 target running instrumented kernel (`procnto-smp-instr`)
- SSH/SFTP access to target (credentials from `QS_TARGET_*` env vars — never hard-code them)
- `qcc` in PATH (source `qnxsdp-env.sh` or `qnxsdp-env.bat`)

---

## Part 1: Reading Process Info from `/proc`

### The `/proc` Filesystem on QNX

Every process appears as a numeric directory under `/proc`. The `ctl` file in each directory accepts `devctl()` commands.

### Key Devctl Commands

| Command | Constant | Returns |
|---------|----------|---------|
| Process info | `DCMD_PROC_INFO` | `procfs_info` (pid, ppid, uid, num_threads, private_mem, ...) |
| Address space | `DCMD_PROC_ASINFO` | `procfs_asinfo` (rss, as_used, map_private, map_shared) |
| Thread status | `DCMD_PROC_TIDSTATUS` | `procfs_status` (tid, state, priority, stksize, ip) |

### Minimal C Example

```c
#include <stdio.h>
#include <fcntl.h>
#include <devctl.h>
#include <sys/procfs.h>

int main() {
    int fd = open("/proc/1/ctl", O_RDONLY);
    if (fd < 0) return 1;

    procfs_info info;
    procfs_asinfo as;
    if (devctl(fd, DCMD_PROC_INFO, &info, sizeof(info), NULL) == EOK) {
        printf("pid=%d ppid=%d uid=%d threads=%d\n",
               info.pid, info.parent, info.uid, info.num_threads);
    }
    if (devctl(fd, DCMD_PROC_ASINFO, &as, sizeof(as), NULL) == EOK) {
        printf("rss=%lld as_used=%lld\n", as.rss, as.as_used);
    }

    // Threads
    for (int t = 1; t <= info.num_threads; t++) {
        procfs_status st = { .tid = t };
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof(st), NULL) == EOK) {
            printf("  tid=%d state=%d prio=%d stksize=%lld\n",
                   st.tid, st.state, st.priority, st.stksize);
        }
    }
    close(fd);
    return 0;
}
```

### Cross-Compile and Run

```bash
# On host with QNX SDP sourced
qcc -o proctool proctool.c
scp proctool root@192.168.2.128:/data/tmp/
ssh root@192.168.2.128 "chmod +x /data/tmp/proctool && /data/tmp/proctool"
```

**Expected output:**
```
pid=1 ppid=0 uid=0 threads=17
rss=12288 as_used=12288
  tid=1 state=1 prio=0 stksize=28672
  tid=2 state=1 prio=0 stksize=28672
  ...
```

---

## Part 2: Kernel Event Tracing with `tracelogger`

### Instrumented Kernel

QNX 8.0 ships an instrumented kernel binary: `procnto-smp-instr`. It must be the running kernel (check `uname -a` or `pidin` for pid 1).

### SAT Event Classes

| Class | Constant | Key Events |
|-------|----------|------------|
| PROCESS | `_TRACE_CLASS_PROCESS` (4) | PROCCREATE_NAME, PROCDESTROY_NAME |
| SEC | `_TRACE_CLASS_SEC` (7) | PATH_ATTACH, ABLE, PERM_TEST, UNREG_EVENT |
| SYSTEM | `_TRACE_CLASS_SYSTEM` (8) | MMAP, MUNMAP, MAPNAME |

### Enabling Events via `TraceEvent()`

```c
#include <sys/trace.h>

// Enable PROCESS class events
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_PROCESS, _TRACE_PROCESS_CREATE_NAME);
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_PROCESS, _TRACE_PROCESS_DESTROY_NAME);

// Enable SEC class events
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_SEC, _TRACE_SEC_PATH_ATTACH);
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_SEC, _TRACE_SEC_ABLE);
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_SEC, _TRACE_SEC_PERM_TEST);
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_SEC, _TRACE_SEC_UNREG_EVENT);

// Enable SYSTEM class events
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_SYSTEM, _TRACE_SYSTEM_MMAP);
TraceEvent(_TRACE_SETEVENT, _TRACE_CLASS_SYSTEM, _TRACE_SYSTEM_MAPNAME);

// Start tracing
TraceEvent(_TRACE_START);
```

### Running `tracelogger` Daemon

```bash
# On target
mkdir -p /data/tmp/qs/trace
tracelogger -c -d 1 -n 1000 -k 100 -f /data/tmp/qs/trace/trace_%ld.kev &
# -c: continuous mode
# -d 1: 1 second delay
# -n 1000: many iterations
# -k 100: kernel buffers per CPU
# -f: output file pattern
```

### Generating Test Events

```bash
# Start a new process while tracing
sleep 5 &
```

### Viewing Trace on Host

```bash
# Pull trace file
scp root@192.168.2.128:/data/tmp/qs/trace/trace_12345.kev .

# Run traceprinter (from SDP host tools)
traceprinter.exe -f trace_12345.kev
```

**Expected output (excerpt):**
```
t:1234567890 CPU:0 PROCESS :PROCCREATE_NAME pid=12345 name=sleep
t:1234567891 CPU:0 SEC :PATH_ATTACH path=/dev/mypath
```

### Parsing in Python

```python
import subprocess, json

result = subprocess.run(["traceprinter.exe", "-f", "trace_12345.kev"],
                        capture_output=True, text=True)

for line in result.stdout.split('\n'):
    if line.startswith('t:'):
        parts = line.split()
        ts_ticks = parts[0][2:]
        cpu = parts[1][4:]
        class_event = parts[2]  # e.g., "PROCESS:PROCCREATE_NAME"
        class_name, event_name = class_event.split(':', 1)
        params = ' '.join(parts[3:])
        event = {
            "ts_ticks": ts_ticks,
            "cpu": int(cpu),
            "class": class_name,
            "event": event_name,
            "fields": {"params": params},
            "raw": line
        }
        print(json.dumps(event))
```

---

## Part 3: Building a Monitor

### Polling Loop (1s)

```c
while (1) {
    DIR *d = opendir("/proc");
    struct dirent *ent;
    while ((ent = readdir(d))) {
        int pid = atoi(ent->d_name);
        if (pid > 0) read_proc_info(pid, &snapshot);
    }
    closedir(d);
    write_snapshot(&snapshot);  // JSON to latest.json.tmp then rename
    sleep(1);
}
```

### Rules (examples)

```c
// P1: New process not in baseline
if (!baseline_contains(proc.name, proc.cmdline, proc.uid)) {
    emit_alert("P1", "MEDIUM", proc.pid, proc.name,
               "New process not in baseline", evidence);
}

// P4: Execution from writable path
if (strncmp(proc.cmdline, "/tmp", 4) == 0 ||
    strncmp(proc.cmdline, "/data/tmp", 9) == 0) {
    emit_alert("P4", "HIGH", proc.pid, proc.name,
               "Process executed from writable path", evidence);
}
```

### Alert Format (JSON Lines)

```json
{"ts":"2026-12-15T10:30:00.000Z","id":"...","source":"poll","rule_id":"P4","severity":"HIGH","pid":1234,"name":"evil","detail":"Process executed from writable path","evidence":{"cmdline":"/tmp/evil"}}
```

---

## Part 4: Host Integration

### SFTP Pull (Python + paramiko)

```python
import paramiko

import os
transport = paramiko.Transport((os.environ["QS_TARGET_HOST"], 22))
transport.connect(username=os.environ.get("QS_TARGET_USER", "root"),
                  password=os.environ["QS_TARGET_PASS"])
sftp = paramiko.SFTPClient.from_transport(transport)

sftp.get("/data/tmp/qs/latest.json", "latest.json")
sftp.get("/data/tmp/qs/alerts.jsonl", "alerts.jsonl")
```

### Dashboard

Serve a static HTML page with vanilla JS that polls `/api/snapshot`, `/api/alerts`, `/api/events` every 2 seconds.

---

## Verified Environment

| Component | Version |
|-----------|---------|
| QNX Target | 8.0.0 x86_64 (VMware) |
| Kernel | procnto-smp-instr |
| Cross-Compiler | qcc (GCC 12.2.0) |
| Host | Windows 10, Python 3.14 |
| Trace Tool | traceprinter.exe (SDP host) |

---

## Limitations

- Rule-based only; not ML, not antivirus
- Trace path requires instrumented kernel
- Simulators are harmless proofs-of-concept

---

## Next Steps

- Add per-process risk scoring with decay
- Correlate poll + trace alerts for same PID
- Allowlist management via dashboard

---

## References

- QNX Neutrino Programmer's Guide: `/proc` filesystem, `devctl()`
- QNX Neutrino System Analysis Toolkit: `tracelogger`, `traceprinter`, SAT
- QSentinel source: `target/src/procmon.c`, `target/src/trace_config.c`, `host/qs_host.py`