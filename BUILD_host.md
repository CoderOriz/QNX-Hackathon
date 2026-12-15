# BUILD_host.md — Teammate (host engineer + docs/video)

> ⚠️ AGENT INSTRUCTIONS: You are building ONLY the items in this file. Nothing else. Build exactly as specified. Read BUILD.md first; its contracts and DO NOT list apply.

## Your Scope
The public repo, the host program that pulls and parses target data, trace rules, the dashboard, and every written/recorded submission item.

## Your Files
- `LICENSE` (MIT), `README.md`, `.gitignore` (ignores `host/out/`).
- `host/qs_host.py`, `host/dashboard/index.html`, `host/out/` (generated).
- `config/allowlist.json`.
- `docs/architecture.md`, `docs/evidence.md`, `docs/codelab.md`.
- `demo/script.md`.

## Your Tasks (ordered by priority)

### Task T0-B: Repo skeleton
- What to build: a NEW public GitHub repo created today (not a fork), MIT LICENSE committed so the About section shows it, the folder tree from BUILD.md with placeholder files, `.gitignore`.
- Acceptance: repo page shows the MIT license in About; folder tree matches BUILD.md exactly.

### Task T1-4: Host puller and terminal view
- What to build: `qs_host.py --watch` reads `QS_TARGET_HOST/USER/PASS` from the environment, connects with paramiko SFTP, and every 2 s downloads `/data/tmp/qs/latest.json` and new lines of `/data/tmp/qs/alerts.jsonl` (track byte offset). Prints each new alert as one line: time, severity, rule, pid, name, detail.
- Edge behavior: if the connection drops, print `disconnected, retrying` and retry every 3 s. If a JSON line is invalid, skip it and increment a counter shown at exit.
- Acceptance: while Devesh runs S1–S4 on the target, each alert appears on the host within 4 s.

### Task T2-1: Trace parser
- What to build: `qs_host.py --trace` downloads new `*.kev` files from `/data/tmp/qs/trace/`, runs `traceprinter.exe -f <file>` (path from env `QS_TRACEPRINTER`, default `traceprinter`), parses each event line (`t:... CPU:nn CLASS :EVENT params`) into the trace event contract, and appends to `host/out/events.jsonl`. Keep the raw line.
- `VERIFY:` exact parameter formatting for PROCCREATE_NAME, PATH_ATTACH, MAPNAME using real traceprinter output before writing the parser. Unparsed lines are kept with `class` = `UNKNOWN`.
- Acceptance: parsing Devesh's sample trace gives at least one event with `event` = `PROCCREATE_NAME` and the correct process name.

### Task T2-2: Trace rules K1, K2
- What to build: K1 (15 or more PROCCREATE_NAME in 5 s) and K2 (PATH_ATTACH to a path not in `allowlist.json`) per the Rule Catalog; write to `host/out/alerts_trace.jsonl` using the alert contract with `source` = `trace`.
- Acceptance: S5 produces one K1 alert; S6 produces one K2 alert naming the path.

### Task T3-1: Dashboard
- What to build: `qs_host.py --serve` serves `dashboard/index.html` on `127.0.0.1:8765` and JSON endpoints `/api/snapshot`, `/api/alerts`, `/api/events` that return the latest data. The page polls every 2 s and shows: alert feed (color by severity), process table (pid, name, threads, RSS, risk), and counters (alerts by severity, processes, trace events). Dark and light friendly colors, readable at 1080p for the video.
- Edge behavior: if no data yet, show "waiting for target". Never show the target password or IP.
- Acceptance: dashboard shows a HIGH alert within 4 s of running S4 on the target.

### Task T3-2 (host part): K3, K4, K5
- Implement per Rule Catalog. Drop K5 if event payloads do not clearly indicate denial; record that decision in `docs/evidence.md`.

### Task T3-3: Risk score and correlation
- What to build: per-pid risk = sum of weights (LOW 5, MEDIUM 15, HIGH 30) of alerts in the last 60 s, capped at 100, shown in the process table; if poll and trace alerts exist for the same pid within 10 s, show one combined line "corroborated by kernel trace".

### Task T4-1: Expected-behavior list
- What to build: a dashboard button "mark expected" on an alert that adds the name to a host-side file `host/out/expected.json`, and suppresses the alert display for that name. Does not change the target baseline.

### Task T4-2: CSV export
- What to build: `/api/export.csv` returning all alerts with the alert contract columns.

### Task T4-3: Codelab
- What to build: `docs/codelab.md`, a step-by-step tutorial authored today: reading process info from `/proc` on QNX 8.0 and capturing kernel events with tracelogger/traceprinter. Only include steps that were actually run on the target. Link it in the Devpost codelab field.

### Task T1-6: Submission package
- `README.md`: title, one-paragraph pitch, QNX version (8.0.0), target (x86_64 QNX 8.0 VM on VMware, state exactly what was used), toolchain (SDP 8.0, `qcc`), build steps, run steps, simulator list with expected alerts, limitations, license. A "How QSentinel uses QNX" section naming the files and calls from the Evidence list.
- `docs/evidence.md`: table mapping each claim to a file, function or recorded output (for judges).
- Devpost text: Inspiration, What it does, How it uses QNX, Challenges, Limitations (explicit: rule-based, not antivirus, not trained ML), What's next.
- `demo/script.md` + recorded video: under 3 minutes, shows the target running QNX (uname visible), starting `procmon`, running 3–5 simulators, alerts appearing on the dashboard or terminal. No copyrighted music, no third-party logos. Upload to YouTube as public.
- Devpost form: category Automotive & Mobility, repo URL, video URL, codelab URL if done.

## Contracts You Must Honor
Alert, trace event, snapshot, and environment-variable contracts in BUILD.md.

## DO NOT
- Do not build anything outside your scope list.
- Do not modify files in `target/` or `sim/`.
- Do not change the shared contract definitions.
- Do not add packages without updating the master BUILD.md first.
- Do not commit credentials, IP addresses, trace files from the user's machine paths, or the feasibility report as-is (it contains a password).
- Do not write "detects malware", "detects viruses", or "AI attack detection" anywhere.
