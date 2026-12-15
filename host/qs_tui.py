#!/usr/bin/env python3
"""
qs_tui.py - interactive ASCII-only control surface for QSentinel.

No emojis, no Unicode box drawing: every output character is 7-bit ASCII.
Connects to every project component: build, deploy, learn/monitor, tests,
simulators S1-S6, host tools (watch/trace/serve), and target selection with
a graceful VMware fallback when QEMU fails.
"""

import argparse
import os
import queue
import subprocess
import sys
import threading
import time
from collections import deque
from pathlib import Path

import qs_remote

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TARGET_DIR = ROOT / "target"
SIM_DIR = ROOT / "sim"
HOST_DIR = ROOT / "host"
CONFIG_DIR = ROOT / "config"
REMOTE = "/data/tmp/qs"

W, H = 78, 30


def read_key(timeout=0.1):
    """Return a key string, None on timeout. Works on Windows and POSIX."""
    if os.name == "nt":
        import msvcrt

        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if msvcrt.kbhit():
                ch = msvcrt.getch()
                if ch in (b"\x00", b"\xe0"):
                    code = msvcrt.getch()
                    return {b"H": "UP", b"P": "DOWN", b"K": "LEFT", b"M": "RIGHT"}.get(code, "")
                try:
                    return ch.decode("ascii")
                except Exception:
                    return ""
            time.sleep(0.02)
        return None
    import select
    import termios
    import tty

    fd = sys.stdin.fileno()
    old = termios.tcgetattr(fd)
    try:
        tty.setcbreak(fd)
        ready, _, _ = select.select([fd], [], [], timeout)
        if not ready:
            return None
        ch = sys.stdin.read(1)
        if ch == "\x1b":
            nxt = sys.stdin.read(2)
            return {"[A": "UP", "[B": "DOWN"}.get(nxt, "")
        return ch
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, old)


class App:
    def __init__(self):
        self.mode = "VMWARE"  # VMWARE | QEMU | FALLBACK
        self.host = os.environ.get("QS_TARGET_HOST", "192.168.2.128")
        self.port = int(os.environ.get("QS_TARGET_PORT", "22"))
        self.user = os.environ.get("QS_TARGET_USER", "root")
        self.logs = deque(maxlen=200)
        self.q = queue.Queue()
        self.menu = "main"
        self.sel = 0
        self.running = True
        self.host_proc = None
        self.qemu_proc = None
        self.busy = False
        self.learn_secs = 10
        self.selected_sims = set()
        self.log(f"QSentinel TUI ready. Target {self.user}@{self.host}:{self.port}")

    # ---------------- logging ----------------
    def log(self, text):
        for line in str(text).splitlines() or [""]:
            clean = "".join(c if 32 <= ord(c) < 127 else " " for c in line)
            self.logs.append(clean.rstrip()[:W - 4])

    def pump(self):
        while True:
            try:
                item = self.q.get_nowait()
            except queue.Empty:
                break
            self.log(item)

    def spawn(self, fn, *args):
        if self.busy:
            self.log("BUSY: another action is running")
            return
        self.busy = True

        def wrap():
            try:
                fn(*args)
            except Exception as e:
                self.q.put(f"ERROR: {e}")
            finally:
                self.busy = False
                self.q.put("--- done ---")

        threading.Thread(target=wrap, daemon=True).start()

    def remote(self, cmd, ignore=False):
        rc, out, err = qs_remote.run(cmd, ignore=ignore)
        for line in (out + err).splitlines():
            self.q.put(line)
        return rc

    # ---------------- menus ----------------
    def items(self):
        if self.menu == "main":
            return [
                ("1", "Target / config", self.menu_target),
                ("2", "Build binaries (qcc/make)", self.a_build),
                ("3", "Deploy to target (SFTP)", self.a_deploy),
                ("4", "Learn baseline", self.a_learn),
                ("5", "Start monitor", self.a_monitor_start),
                ("6", "Stop monitor", self.a_monitor_stop),
                ("7", "Tests", self.menu_tests),
                ("8", "Simulators", self.menu_sims),
                ("9", "Host tools", self.menu_host),
                ("0", "View alerts / snapshot", self.a_view),
                ("q", "Quit", self.a_quit),
            ]
        if self.menu == "target":
            return [
                ("1", "Use VMware/direct target", self.a_vmware),
                ("2", "Use QEMU (fallback on failure)", self.a_qemu),
                ("3", "Show config / credentials state", self.a_config),
                ("b", "Back", self.a_back),
            ]
        if self.menu == "tests":
            return [
                ("1", "Kernel identity (uname -a)", self.a_uname),
                ("2", "Process enumeration (latest.json)", self.a_procs),
                ("3", "procmon --version smoke check", self.a_version),
                ("4", "hello / proctool from QS_TESTS_DIR", self.a_feasibility),
                ("b", "Back", self.a_back),
            ]
        if self.menu == "sims":
            return [
                ("1", "Run S1-S4 SAFE sequence (cooldowns)", self.a_safe_seq),
                ("2", "S1 new process", lambda: self.a_sim("s1_new_process.sh")),
                ("3", "S2 memory growth", lambda: self.a_sim("s2_mem_growth.sh")),
                ("4", "S3 thread spike", lambda: self.a_sim("s3_thread_spike.sh")),
                ("5", "S4 writable path", lambda: self.a_sim("s4_run_from_tmp.sh")),
                ("6", "S5 spawn burst (needs trace)", lambda: self.a_sim("s5_spawn_burst.sh")),
                ("7", "S6 rogue path (needs trace)", lambda: self.a_sim("s6_rogue_path.sh")),
                ("8", "Stop simulators", self.a_stop_sims),
                ("9", "Tail alerts.jsonl", self.a_tail),
                ("b", "Back", self.a_back),
            ]
        if self.menu == "host":
            return [
                ("1", "Watch alerts (qs_host.py --watch)", self.a_watch),
                ("2", "Parse trace (qs_host.py --trace)", self.a_trace),
                ("3", "Serve dashboard (--serve)", self.a_serve),
                ("4", "Stop host tool", self.a_stop_host),
                ("b", "Back", self.a_back),
            ]
        return []

    # ---------------- actions: menus ----------------
    def menu_target(self):
        self.menu, self.sel = "target", 0

    def menu_tests(self):
        self.menu, self.sel = "tests", 0

    def menu_sims(self):
        self.menu, self.sel = "sims", 0

    def menu_host(self):
        self.menu, self.sel = "host", 0

    def a_back(self):
        self.menu, self.sel = "main", 0

    def a_quit(self):
        self.log("Quitting (target left as-is)")
        self.running = False

    def a_config(self):
        state = "SET" if qs_remote.configured() else "NOT SET (export QS_TARGET_PASS)"
        self.log(f"host={self.host} port={self.port} user={self.user} pass={state}")
        self.log(f"QEMU_ENABLED={os.environ.get('QS_QEMU_ENABLED','0')} mode={self.mode}")

    def a_vmware(self):
        self.mode = "VMWARE"
        self.host = os.environ.get("QS_TARGET_HOST", "192.168.2.128")
        self.port = int(os.environ.get("QS_TARGET_PORT", "22"))
        os.environ["QS_TARGET_HOST"] = self.host
        os.environ["QS_TARGET_PORT"] = str(self.port)
        self.log(f"Target set to VMware/direct {self.user}@{self.host}:{self.port}")

    def a_qemu(self):
        opts = {
            "disk": os.environ.get("QS_QEMU_DISK", ""),
            "machine": os.environ.get("QS_QEMU_MACHINE", "pc-i440fx-8.2"),
            "accel": os.environ.get("QS_QEMU_ACCEL", "tcg"),
            "memory": int(os.environ.get("QS_QEMU_RAM", "2048")),
            "cpus": int(os.environ.get("QS_QEMU_CPUS", "2")),
            "drive": os.environ.get("QS_QEMU_DRIVE", "ide"),
            "nic": os.environ.get("QS_QEMU_NIC", "e1000"),
            "port": int(os.environ.get("QS_QEMU_PORT", "2222")),
            "timeout": int(os.environ.get("QS_QEMU_TIMEOUT", "240")),
        }

        def do():
            try:
                host, port, proc = qs_remote.bring_up_qemu(opts)
                self.qemu_proc = proc
                self.mode = "QEMU"
                self.host, self.port = host, port
                os.environ["QS_TARGET_HOST"] = host
                os.environ["QS_TARGET_PORT"] = str(port)
                self.q.put(f"QEMU up: {host}:{port}")
            except Exception as e:
                for line in qs_remote.fallback_banner(str(e)):
                    self.q.put(line)
                self.a_vmware()
                self.mode = "FALLBACK"
                self.q.put("Falling back to VMware; continue with menu 3+")

        self.spawn(do)

    # ---------------- actions: pipeline ----------------
    def a_build(self):
        def do():
            from shutil import which

            env = qs_remote.sdp_env()
            # Windows CreateProcess resolves a bare name against the parent's
            # PATH, not env["PATH"] - pass absolute executables.
            make = which("make", path=env["PATH"])
            qcc = which("qcc", path=env["PATH"])
            if not make:
                raise RuntimeError("make not found in SDP PATH")
            self.q.put("make clean all ...")
            r = subprocess.run([make, "clean", "all"], cwd=str(TARGET_DIR), env=env,
                               capture_output=True, text=True)
            for line in (r.stdout + r.stderr).splitlines():
                self.q.put(line)
            if r.returncode:
                raise RuntimeError("make failed")
            src = TARGET_DIR / "src" / "sim_newproc.c"
            if src.exists() and qcc:
                r = subprocess.run(
                    [qcc, "-Wall", "-O2", "-std=c11", "-D_POSIX_C_SOURCE=200809L",
                     "-o", "sim_newproc", "src/sim_newproc.c"],
                    cwd=str(TARGET_DIR), env=env, capture_output=True, text=True)
                for line in (r.stdout + r.stderr).splitlines():
                    self.q.put(line)
                if r.returncode:
                    raise RuntimeError("qcc sim_newproc failed")
            self.q.put("BUILD OK")

        self.spawn(do)

    def a_deploy(self):
        def do():
            for d in ("trace", "sim"):
                self.remote(f"mkdir -p {REMOTE}/{d}")
            self.remote(f"pidin | grep procmon | while read pid rest; do kill $pid 2>/dev/null; done; sleep 1; echo STOPPED", ignore=True)
            for b in ("procmon", "trace_config", "rogue_attach", "memhog", "threadhog", "sim_newproc"):
                p = TARGET_DIR / b
                if p.exists():
                    qs_remote.put(str(p), f"{REMOTE}/{b}")
                    self.q.put(f"put {b}")
            for c in ("rules.json", "allowlist.json"):
                p = CONFIG_DIR / c
                if p.exists():
                    qs_remote.put(str(p), f"{REMOTE}/{c}")
            for sh in SIM_DIR.glob("*.sh"):
                qs_remote.put(str(sh), f"{REMOTE}/sim/{sh.name}")
            self.remote(f"chmod +x {REMOTE}/procmon {REMOTE}/trace_config {REMOTE}/*hog {REMOTE}/sim* {REMOTE}/sim/*.sh 2>/dev/null; echo DEPLOY_OK", ignore=True)
            self.q.put("DEPLOY OK")

        self.spawn(do)

    def a_learn(self):
        self.spawn(lambda: (self.q.put(f"Learning {self.learn_secs}s ..."),
                            self.remote(f"{REMOTE}/procmon --learn {self.learn_secs}"),
                            self.q.put("LEARN OK")))

    def a_monitor_start(self):
        def do():
            self.remote(f"pidin | grep procmon | while read pid rest; do kill $pid 2>/dev/null; done; sleep 1; nohup {REMOTE}/procmon --monitor > /tmp/procmon.log 2>&1 & echo STARTED", ignore=True)
            self.remote(f"head -4 {REMOTE}/latest.json", ignore=True)
            self.q.put("MONITOR STARTED")

        self.spawn(do)

    def a_monitor_stop(self):
        self.spawn(lambda: (self.remote(f"pidin | grep procmon | while read pid rest; do kill $pid 2>/dev/null; done; echo STOPPED", ignore=True),
                            self.q.put("MONITOR STOPPED")))

    # ---------------- actions: tests ----------------
    def a_uname(self):
        self.spawn(lambda: self.remote("uname -a"))

    def a_procs(self):
        self.spawn(lambda: self.remote(f"head -12 {REMOTE}/latest.json; echo ---; /proc/boot/pidin | head -8", ignore=True))

    def a_version(self):
        self.spawn(lambda: self.remote(f"{REMOTE}/procmon --version"))

    def a_feasibility(self):
        def do():
            td = os.environ.get("QS_TESTS_DIR", str(ROOT.parent / "qnx-tests"))
            for name in ("hello", "proctool"):
                p = Path(td) / name
                if p.exists():
                    qs_remote.put(str(p), f"{REMOTE}/{name}")
                    self.remote(f"chmod +x {REMOTE}/{name}; {REMOTE}/{name}", ignore=True)
                else:
                    self.q.put(f"skip {name}: not found in {td}")
            self.q.put("FEASIBILITY DONE")

        self.spawn(do)

    # ---------------- actions: simulators ----------------
    def _sim_start(self, script):
        self.remote(f"{REMOTE}/sim/{script} > /tmp/sim.log 2>&1 & echo SIM_STARTED", ignore=True)

    def a_sim(self, script):
        self.spawn(lambda: (self._sim_start(script), self.q.put(f"{script} started (detached)")))

    def a_safe_seq(self):
        def do():
            wait = 35
            for name in ("s1_new_process.sh", "s4_run_from_tmp.sh"):
                self.q.put(f"waiting {wait}s for cooldown ...")
                time.sleep(wait)
                self._sim_start(name)
                time.sleep(4)
                self.remote(f"pidin | grep sim_s | while read pid rest; do kill $pid 2>/dev/null; done; echo SIM_STOPPED", ignore=True)
                self.q.put(f"{name} fired + stopped")
            self._sim_start("s2_mem_growth.sh")
            self.remote("sleep 8; tail -8 /data/tmp/qs/alerts.jsonl", ignore=True)
            self.q.put("SAFE SEQUENCE DONE")

        self.spawn(do)

    def a_stop_sims(self):
        self.spawn(lambda: (self.remote(f"pidin | grep sim_s | while read pid rest; do kill $pid 2>/dev/null; done; pidin | grep memhog | while read pid rest; do kill $pid 2>/dev/null; done; echo SIMS_STOPPED", ignore=True),
                            self.q.put("SIMS STOPPED")))

    def a_tail(self):
        self.spawn(lambda: self.remote(f"tail -20 {REMOTE}/alerts.jsonl", ignore=True))

    # ---------------- actions: host tools ----------------
    def _host_launch(self, flag):
        if self.host_proc and self.host_proc.poll() is None:
            self.q.put("host tool already running - stop it first")
            return
        env = qs_remote.sdp_env()
        env["QS_TARGET_HOST"] = self.host
        env["QS_TARGET_PORT"] = str(self.port)
        self.host_proc = subprocess.Popen(
            [sys.executable, str(HOST_DIR / "qs_host.py"), flag],
            cwd=str(HOST_DIR), env=env,
        )
        self.q.put(f"launched qs_host.py {flag} (pid {self.host_proc.pid})")

    def a_watch(self):
        self.spawn(lambda: self._host_launch("--watch"))

    def a_trace(self):
        self.spawn(lambda: self._host_launch("--trace"))

    def a_serve(self):
        def do():
            self._host_launch("--serve")
            self.q.put("dashboard: http://127.0.0.1:8765")
        self.spawn(do)

    def a_stop_host(self):
        def do():
            if self.host_proc and self.host_proc.poll() is None:
                self.host_proc.terminate()
                self.q.put("host tool stopped")
            else:
                self.q.put("no host tool running")
        self.spawn(do)

    def a_view(self):
        self.spawn(lambda: (self.remote(f"head -20 {REMOTE}/latest.json; echo ---ALERTS---; tail -8 {REMOTE}/alerts.jsonl", ignore=True)))

    # ---------------- render ----------------
    def frame(self):
        lines = []
        bar = "+" + "-" * (W - 2) + "+"
        lines.append(bar)
        lines.append("|" + " QSENTINEL :: QNX 8.0 BEHAVIORAL BREACH TRACKER ".center(W - 2) + "|")
        lines.append(bar)
        cred = "SET" if qs_remote.configured() else "NOT SET"
        status = (f" TARGET {self.mode} {self.user}@{self.host}:{self.port} "
                  f"PASS {cred} BUSY {'Y' if self.busy else 'N'}")
        lines.append("|" + status.ljust(W - 2) + "|")
        lines.append(bar)
        lines.append("| MENU" + " " * (W - 7) + "|")
        items = self.items()
        for i, (key, label, _) in enumerate(items):
            marker = ">" if i == self.sel else " "
            row = f" {marker} [{key}] {label}"
            lines.append("|" + row.ljust(W - 2) + "|")
        while len(lines) < 17:
            lines.append("|" + " " * (W - 2) + "|")
        lines.append(bar)
        lines.append("| LOG" + " " * (W - 6) + "|")
        visible = list(self.logs)[-12:]
        for ln in visible:
            lines.append("| " + ln[:W - 4].ljust(W - 4) + " |")
        lines.append(bar)
        lines.append("| up/down move  enter run  number jump  q quit".ljust(W - 1) + "|")
        lines.append(bar)
        return "\n".join(lines[:H])

    def activate(self):
        items = self.items()
        if not items:
            return
        _, _, fn = items[self.sel]
        fn()

    def key(self, k):
        if k == "UP":
            items = self.items()
            self.sel = (self.sel - 1) % len(items)
        elif k == "DOWN":
            items = self.items()
            self.sel = (self.sel + 1) % len(items)
        elif k in ("\n", "\r"):
            self.activate()
        elif k == "q" and self.menu != "main":
            self.a_back()
        else:
            for i, (key, _, _) in enumerate(self.items()):
                if key == k:
                    self.sel = i
                    self.activate()
                    break

    def run(self):
        sys.stdout.write("\x1b[?1049h\x1b[2J\x1b[?25l")
        try:
            while self.running:
                self.pump()
                sys.stdout.write("\x1b[H" + self.frame())
                sys.stdout.flush()
                k = read_key(0.1)
                if k:
                    self.key(k)
        finally:
            sys.stdout.write("\x1b[?25h\x1b[?1049l")
            if self.qemu_proc:
                qs_remote.stop_qemu(self.qemu_proc)
            if self.host_proc and self.host_proc.poll() is None:
                self.host_proc.terminate()


def demo():
    """Non-interactive: print several frames so the TUI can be seen/captured."""
    app = App()
    screens = [("MAIN MENU", app.frame())]
    app.menu, app.sel = "tests", 0
    screens.append(("TESTS MENU", app.frame()))
    app.menu, app.sel = "sims", 0
    screens.append(("SIMULATOR MENU", app.frame()))
    app.menu, app.sel = "main", 0
    app.log("uname output: QNX noname 8.0.0 2026/10/30 x86pc x86_64")
    app.log("procmon --version: QSentinel procmon version 1.0.0")
    app.log("P1 MEDIUM alert fired for /data/tmp/qs/sim/sim_s1/sleep")
    screens.append(("AFTER RUNNING TESTS", app.frame()))
    for title, frame in screens:
        print(f"\n=== {title} ===")
        print(frame)


def main():
    ap = argparse.ArgumentParser(description="QSentinel interactive ASCII TUI")
    ap.add_argument("--dump", action="store_true", help="render one static frame to stdout")
    ap.add_argument("--demo", action="store_true", help="print a scripted walkthrough of screens")
    args = ap.parse_args()

    if args.dump:
        print(App().frame())
        return
    if args.demo:
        demo()
        return

    if not qs_remote.configured():
        # No in-app secret prompt: env-only, shown as a clear state in the UI.
        print("QS_TARGET_PASS not set - export QS_TARGET_* env vars before launching", file=sys.stderr)
    App().run()


if __name__ == "__main__":
    main()
