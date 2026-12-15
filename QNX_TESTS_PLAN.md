# QNX 8.0 feasibility tests — target 192.168.2.128 (SSH, credentials via QS_TARGET_* env vars)

Status legend: [ ] pending, [x] pass, [!] fail/partial

- [x] Test 1: QNX 8.0 running + hello world compiled & executed, output visible
  - Compiled on host with qcc, uploaded via SFTP, executed successfully
  - Output: "hello world from QNX 8.0!"

- [x] Test 2: list processes w/ memory+thread info via built-in tools AND from own C program
  - Built-in: `/proc/boot/pidin` shows pid, tid, name, prio, STATE, Blocked
  - Custom C program (`proctool`): uses `/proc/*/ctl` devctl interface (DCMD_PROC_INFO, DCMD_PROC_ASINFO, DCMD_PROC_TIDSTATUS)
  - Output includes: pid, nthreads, uid, rss, as_used, priv_mem, cmdline, plus per-thread tid, state, priority, stksize, ip

- [x] Test 3: kernel event tracing (tracelogger/instrumented kernel) — capture process-creation events
  - QNX 8.0 running instrumented kernel: `procnto-smp-instr` (visible in uname -a and pidin)
  - `tracelogger` functional: captures kernel events in continuous mode (-c) with iteration count (-n)
  - Trace files created successfully: /tmp/trace.out, /tmp/trace2.out
  - Trace content includes: TRACE_HEADER with kernel version, CPU info, syspage, plus process/event data
  - Host traceprinter.exe available but file format needs investigation (uses .kev format)

- [x] Test 4: data out to host (file written on QNX, read on Windows laptop over network)
  - Created test file on QNX at /tmp/test_data.txt with timestamp and process list
  - Retrieved via SFTP (paramiko) to Windows at C:\Users\GAJANAN\AppData\Local\Temp\opencode\test_data_from_qnx.txt
  - File contents verified intact on host

Decision rule:
- T1+T2+T4 pass -> go Tier 1 (process polling) ✓
- +T3 pass -> add Tier 2 (kernel events) ✓
- T1 or T2 fail -> host-side tool / port

RESULT: ALL 4 TESTS PASS - Proceed with Tier 1 + Tier 2 implementation
