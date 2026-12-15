#!/usr/bin/env python3
"""
qs_host.py — QSentinel host-side tool
Pulls data from QNX target via SFTP, parses alerts, serves dashboard
"""

import os
import sys
import json
import time
import argparse
import threading
import signal
from pathlib import Path
from http.server import HTTPServer, SimpleHTTPRequestHandler
from urllib.parse import urlparse, parse_qs
import paramiko

# ===== Configuration =====
TARGET_HOST = os.environ.get("QS_TARGET_HOST")
TARGET_PORT = int(os.environ.get("QS_TARGET_PORT", "22"))
TARGET_USER = os.environ.get("QS_TARGET_USER", "root")
TARGET_PASS = os.environ.get("QS_TARGET_PASS")
TRACEPRINTER = os.environ.get("QS_TRACEPRINTER", "traceprinter")
TARGET_DIR = "/data/tmp/qs"
HOST_OUT_DIR = Path(__file__).parent / "out"
DASHBOARD_DIR = Path(__file__).parent / "dashboard"

HOST_OUT_DIR.mkdir(exist_ok=True)

# ===== Shared state =====
latest_snapshot = None
poll_alerts = []
trace_alerts = []
trace_events = []
alert_offset = 0
snapshot_lock = threading.Lock()
running = True

# ===== SFTP helpers =====
def get_sftp():
    """Create SFTP connection to target."""
    transport = paramiko.Transport((TARGET_HOST, TARGET_PORT))
    transport.connect(username=TARGET_USER, password=TARGET_PASS)
    sftp = paramiko.SFTPClient.from_transport(transport)
    return sftp, transport

def download_file(sftp, remote_path, local_path):
    """Download a file via SFTP."""
    try:
        sftp.get(remote_path, str(local_path))
        return True
    except FileNotFoundError:
        return False
    except Exception as e:
        print(f"SFTP error downloading {remote_path}: {e}", file=sys.stderr)
        return False

# ===== Parsing =====
def parse_snapshot(data):
    """Parse latest.json into snapshot dict."""
    try:
        return json.loads(data)
    except json.JSONDecodeError as e:
        print(f"JSON decode error in snapshot: {e}", file=sys.stderr)
        return None

def parse_alerts_file(data, offset):
    """Parse new lines from alerts.jsonl starting at byte offset."""
    global alert_offset
    new_alerts = []
    lines = data[offset:].split('\n')
    for line in lines:
        line = line.strip()
        if not line:
            continue
        try:
            alert = json.loads(line)
            new_alerts.append(alert)
        except json.JSONDecodeError:
            pass
    alert_offset = len(data)
    return new_alerts

def parse_traceprinter_output(output):
    """Parse traceprinter output into trace event dicts."""
    events = []
    for line in output.split('\n'):
        line = line.strip()
        if not line:
            continue
        # traceprinter format: t:123456 CPU:0 CLASS :EVENT params...
        if line.startswith('t:'):
            parts = line.split()
            if len(parts) >= 4:
                ts_ticks = parts[0][2:]  # remove 't:'
                cpu = parts[1][4:] if parts[1].startswith('CPU:') else '0'
                # Find class:event
                class_event = None
                for i, p in enumerate(parts):
                    if ':' in p and not p.startswith('t:') and not p.startswith('CPU:'):
                        class_event = p
                        params = ' '.join(parts[i+1:])
                        break
                if class_event:
                    class_name, event_name = class_event.split(':', 1) if ':' in class_event else (class_event, '')
                    events.append({
                        "ts_ticks": ts_ticks,
                        "cpu": int(cpu),
                        "class": class_name,
                        "event": event_name,
                        "fields": {"params": params} if params else {},
                        "raw": line
                    })
                else:
                    events.append({
                        "ts_ticks": ts_ticks,
                        "cpu": int(cpu),
                        "class": "UNKNOWN",
                        "event": "UNKNOWN",
                        "fields": {},
                        "raw": line
                    })
    return events

# ===== Watch mode =====
def watch_loop():
    """Main watch loop: poll target every 2s."""
    global latest_snapshot, poll_alerts, alert_offset, running
    invalid_json_count = 0

    while running:
        try:
            sftp, transport = get_sftp()

            # Download latest.json
            local_latest = HOST_OUT_DIR / "latest.json"
            if download_file(sftp, f"{TARGET_DIR}/latest.json", local_latest):
                with open(local_latest, 'r') as f:
                    data = f.read()
                snap = parse_snapshot(data)
                if snap:
                    with snapshot_lock:
                        latest_snapshot = snap
                else:
                    invalid_json_count += 1

            # Download alerts.jsonl (append-only, track offset)
            local_alerts = HOST_OUT_DIR / "alerts.jsonl"
            if download_file(sftp, f"{TARGET_DIR}/alerts.jsonl", local_alerts):
                with open(local_alerts, 'r') as f:
                    data = f.read()
                new_alerts = parse_alerts_file(data, alert_offset)
                for alert in new_alerts:
                    with snapshot_lock:
                        poll_alerts.append(alert)
                    # Print to terminal
                    print(f"{alert['ts']} {alert['severity']:6} {alert['rule_id']:3} pid={alert['pid']} {alert['name']}: {alert['detail']}")

            transport.close()

        except Exception as e:
            print(f"disconnected, retrying: {e}", file=sys.stderr)
            time.sleep(3)
            continue

        time.sleep(2)

    print(f"Watch stopped. Invalid JSON lines skipped: {invalid_json_count}")

# ===== Trace mode =====
def trace_loop():
    """Download and parse trace files."""
    global trace_events, trace_alerts, running
    processed_files = set()

    while running:
        try:
            sftp, transport = get_sftp()

            # List trace files
            try:
                files = sftp.listdir(f"{TARGET_DIR}/trace")
            except FileNotFoundError:
                files = []

            for fname in files:
                if not fname.endswith('.kev') or fname in processed_files:
                    continue

                local_trace = HOST_OUT_DIR / fname
                if download_file(sftp, f"{TARGET_DIR}/trace/{fname}", local_trace):
                    # Run traceprinter
                    import subprocess
                    result = subprocess.run(
                        [TRACEPRINTER, "-f", str(local_trace)],
                        capture_output=True, text=True, timeout=30
                    )
                    if result.returncode == 0:
                        events = parse_traceprinter_output(result.stdout)
                        with snapshot_lock:
                            trace_events.extend(events)
                        # Write events.jsonl
                        with open(HOST_OUT_DIR / "events.jsonl", 'a') as f:
                            for ev in events:
                                f.write(json.dumps(ev) + '\n')
                        print(f"Parsed {len(events)} events from {fname}")
                    else:
                        print(f"traceprinter failed for {fname}: {result.stderr}", file=sys.stderr)

                    processed_files.add(fname)

            transport.close()

        except Exception as e:
            print(f"Trace loop error: {e}", file=sys.stderr)
            time.sleep(3)
            continue

        time.sleep(5)

# ===== HTTP Server for Dashboard =====
class DashboardHandler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(DASHBOARD_DIR), **kwargs)

    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path

        if path == '/api/snapshot':
            self.send_json_response(get_snapshot_data())
        elif path == '/api/alerts':
            self.send_json_response(get_alerts_data())
        elif path == '/api/events':
            self.send_json_response(get_events_data())
        elif path == '/api/export.csv':
            self.send_csv_response()
        elif path == '/api/expected':
            if parsed.query.startswith('add='):
                self.add_expected(parsed.query[4:])
            else:
                self.send_json_response(get_expected())
        else:
            # Serve static files
            if path == '/' or path == '':
                self.path = '/index.html'
            super().do_GET()

    def send_json_response(self, data):
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Access-Control-Allow-Origin', '*')
        self.end_headers()
        self.wfile.write(json.dumps(data).encode())

    def send_csv_response(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/csv')
        self.send_header('Content-Disposition', 'attachment; filename="alerts.csv"')
        self.end_headers()
        csv_data = generate_csv()
        self.wfile.write(csv_data.encode())

    def add_expected(self, name):
        expected = get_expected()
        expected.add(name)
        save_expected(expected)
        self.send_json_response({"status": "ok", "added": name})

    def log_message(self, format, *args):
        pass  # Suppress default log messages

def get_snapshot_data():
    with snapshot_lock:
        return latest_snapshot or {"waiting": True}

def get_alerts_data():
    with snapshot_lock:
        all_alerts = poll_alerts + trace_alerts
        # Sort by timestamp descending
        all_alerts.sort(key=lambda x: x.get('ts', ''), reverse=True)
        return all_alerts[-200:]  # Last 200

def get_events_data():
    with snapshot_lock:
        return trace_events[-500:]

def get_expected():
    expected_file = HOST_OUT_DIR / "expected.json"
    if expected_file.exists():
        try:
            with open(expected_file) as f:
                return set(json.load(f))
        except:
            pass
    return set()

def save_expected(expected_set):
    expected_file = HOST_OUT_DIR / "expected.json"
    with open(expected_file, 'w') as f:
        json.dump(list(expected_set), f)

def generate_csv():
    lines = ["ts,id,source,rule_id,severity,pid,name,detail,evidence"]
    with snapshot_lock:
        all_alerts = poll_alerts + trace_alerts
    for a in all_alerts:
        evidence = a.get('evidence', '')
        if isinstance(evidence, dict):
            evidence = json.dumps(evidence)
        evidence = str(evidence).replace('"', '""')
        lines.append(f'"{a.get("ts","")}","{a.get("id","")}","{a.get("source","")}",'
                    f'"{a.get("rule_id","")}","{a.get("severity","")}",'
                    f'{a.get("pid","")},"{a.get("name","")}",'
                    f'"{a.get("detail","").replace(chr(34), chr(34)*2)}",'
                    f'"{evidence}"')
    return '\n'.join(lines)

# ===== Main =====
def main():
    global TARGET_HOST, TARGET_USER, TARGET_PASS, running

    parser = argparse.ArgumentParser(description="QSentinel host tool")
    parser.add_argument("--watch", action="store_true", help="Poll target and print alerts to terminal")
    parser.add_argument("--trace", action="store_true", help="Download and parse trace files")
    parser.add_argument("--serve", action="store_true", help="Serve dashboard on http://127.0.0.1:8765")
    args = parser.parse_args()

    if not TARGET_HOST or not TARGET_PASS:
        print("ERROR: Set QS_TARGET_HOST and QS_TARGET_PASS environment variables", file=sys.stderr)
        sys.exit(1)

    if args.watch:
        print("Starting watch mode (Ctrl+C to stop)...")
        signal.signal(signal.SIGINT, lambda s, f: globals().update(running=False))
        watch_loop()

    elif args.trace:
        print("Starting trace mode (Ctrl+C to stop)...")
        signal.signal(signal.SIGINT, lambda s, f: globals().update(running=False))
        trace_loop()

    elif args.serve:
        print("Starting dashboard on http://127.0.0.1:8765")
        print("Endpoints: /api/snapshot, /api/alerts, /api/events, /api/export.csv")
        signal.signal(signal.SIGINT, lambda s, f: globals().update(running=False))

        # Start watch and trace in background
        watch_thread = threading.Thread(target=watch_loop, daemon=True)
        trace_thread = threading.Thread(target=trace_loop, daemon=True)
        watch_thread.start()
        trace_thread.start()

        server = HTTPServer(('127.0.0.1', 8765), DashboardHandler)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            running = False
            server.shutdown()

    else:
        parser.print_help()

if __name__ == "__main__":
    main()