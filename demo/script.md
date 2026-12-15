# QSentinel Demo Script — Under 3 Minutes

## Video Requirements
- Public YouTube upload, no copyrighted music, no third-party logos
- 1080p readable, dark/light friendly
- Record terminal + browser side-by-side or picture-in-picture

---

## Shot List (Timestamps)

| Time | Scene | Action | Owner |
|------|-------|--------|-------|
| 0:00–0:15 | **Title** | Black screen → "QSentinel: Behavioral Breach Tracker on QNX 8.0" | Host |
| 0:15–0:30 | **Target Proof** | SSH to target, run `uname -a`, show `QNX 8.0.0 procnto-smp-instr` | Target |
| 0:30–0:45 | **Start Monitor** | Run `procmon --monitor`; dashboard/terminal shows live processes, zero alerts | Target + Host |
| 0:45–1:10 | **S1: New Process** | Run `sim/s1_new_process.sh`; P1 MEDIUM alert appears | Sim + Host |
| 1:10–1:30 | **S2: Memory Growth** | Run `sim/s2_mem_growth.sh`; P2 MEDIUM alert appears | Sim + Host |
| 1:30–1:50 | **S3: Thread Spike** | Run `sim/s3_thread_spike.sh`; P3 MEDIUM alert appears | Sim + Host |
| 1:50–2:10 | **S4: Writable Path** | Run `sim/s4_run_from_tmp.sh`; P4 HIGH alert (red) appears | Sim + Host |
| 2:10–2:30 | **Trace Path** (if T2 works) | Run `trace_config`, then `sim/s5_spawn_burst.sh` + `sim/s6_rogue_path.sh`; K1/K2 alerts + `traceprinter` evidence | Trace + Host |
| 2:30–2:50 | **Summary Slide** | One slide: How it uses QNX (/proc devctl, instrumented kernel, SAT classes), limitations, what's next | Host |
| 2:50–3:00 | **Credits** | QSentinel v1.0 — MIT — QNX 8.0 | Host |

---

## Terminal Commands (Copy-Paste Ready)

### Target Terminal
```bash
# 1. Show kernel
uname -a

# 2. Start monitor (after deploy)
/data/tmp/qs/procmon --monitor

# 3. Simulators (each in new SSH session or background)
/data/tmp/qs/sim/s1_new_process.sh
/data/tmp/qs/sim/s2_mem_growth.sh
/data/tmp/qs/sim/s3_thread_spike.sh
/data/tmp/qs/sim/s4_run_from_tmp.sh

# 4. Trace path (if working)
/data/tmp/qs/trace_config --duration 60 &
/data/tmp/qs/sim/s5_spawn_burst.sh
/data/tmp/qs/sim/s6_rogue_path.sh
```

### Host Terminal
```bash
# Terminal view
export QS_TARGET_HOST=192.168.2.128
export QS_TARGET_USER=root
export QS_TARGET_PASS=root
python host/qs_host.py --watch

# Dashboard
python host/qs_host.py --serve
# Open http://127.0.0.1:8765
```

### Traceprinter Evidence (if trace works)
```bash
# On host
export QS_TRACEPRINTER="P:/QNXSDP/host/win64/x86_64/usr/bin/traceprinter.exe"
python host/qs_host.py --trace
# Or manual:
traceprinter.exe -f trace_12345.kev | grep PROCCREATE_NAME
```

---

## Dashboard Talking Points

- **Alert Feed**: Color-coded (red=HIGH, yellow=MEDIUM, green=LOW)
- **Process Table**: PID, Name, Threads, RSS, Risk score (0-100)
- **Counters**: Total/High/Medium/Low in last 60s
- **Corroboration**: "✓ corroborated" when poll + trace agree on same PID
- **Export**: `/api/export.csv` for judges

---

## Summary Slide Content (Text Overlay)

```
QSentinel: Behavioral Breach Tracker for QNX 8.0

QNX Features Used:
✓ /proc devctl (DCMD_PROC_INFO, DCMD_PROC_ASINFO, DCMD_PROC_TIDSTATUS)
✓ Instrumented kernel (procnto-smp-instr)
✓ tracelogger / traceprinter
✓ SAT event classes (PROCESS, SEC, SYSTEM)
✓ qcc cross-compilation

Rules: P1–P5 (poll), K1–K5 (trace)
Tier 1: Polling — WORKING
Tier 2: Kernel events — WORKING (if trace proven)

Limitations: Rule-based, not ML, not antivirus
Next: Risk scoring, allowlist, ML on exported data

License: MIT
```

---

## Recording Tips

- Use OBS or Windows Game Bar (Win+G)
- Record at 1080p, 30fps
- Terminal font: 14pt minimum for readability
- Browser zoom: 125% for dashboard
- No mouse cursor trails
- Cut dead air; aim for 2:30–2:50 final runtime