#!/usr/bin/env python3
"""
qs_remote.py - shared host helpers for the QSentinel TUI.

All configuration comes from QS_TARGET_* / QS_QEMU_* environment variables.
No credentials are stored in this file. Uses only the stdlib + paramiko.
"""

import os
import re
import socket
import subprocess
import sys
from pathlib import Path

import paramiko

HOST = os.environ.get("QS_TARGET_HOST", "")
PORT = int(os.environ.get("QS_TARGET_PORT", "22"))
USER = os.environ.get("QS_TARGET_USER", "root")
PASS = os.environ.get("QS_TARGET_PASS", "")


def configured() -> bool:
    """True when host + password are set (password never prompted/stored)."""
    return bool(HOST and PASS)


def sdp_env() -> dict:
    """
    Return an env dict with QNX SDP vars set when a conventional layout exists.
    Walk up from this file's folder to find <sdp>/host/win64/x86_64 and
    <sdp>/target/qnx. A sourced qnxsdp-env.bat is also honored (existing vars
    are left intact).
    """
    env = os.environ.copy()
    here = Path(__file__).resolve().parent
    sdp = None
    for parent in [here] + list(here.parents):
        if (parent / "host" / "win64" / "x86_64" / "usr" / "bin" / "qcc.exe").exists():
            sdp = parent
            break
    if sdp:
        qnx_host = (sdp / "host" / "win64" / "x86_64").as_posix()
        qnx_target = (sdp / "target" / "qnx").as_posix()
        env["QNX_HOST"] = env.get("QNX_HOST", qnx_host)
        env["QNX_TARGET"] = env.get("QNX_TARGET", qnx_target)
        env["MAKEFLAGS"] = env.get("MAKEFLAGS", f"-I{qnx_target}/usr/include")
        env["PATH"] = (
            str(sdp / "host" / "win64" / "x86_64" / "usr" / "bin")
            + os.pathsep
            + str(sdp / "host" / "common" / "bin")
            + os.pathsep
            + env.get("PATH", "")
        )
        tp = sdp / "host" / "win64" / "x86_64" / "usr" / "bin" / "traceprinter.exe"
        if tp.exists():
            env["QS_TRACEPRINTER"] = env.get("QS_TRACEPRINTER", str(tp))
    return env


def connect(host: str = None, port: int = None):
    """Open an SSHClient with the same options the PowerShell pipeline uses."""
    import socket
    user = USER
    passwd = PASS
    target_host = host or HOST
    target_port = port or PORT
    
    def kbdint_handler(title, instructions, prompt_list):
        return [passwd for _ in prompt_list]
    
    # Create socket and transport directly to control auth
    sock = socket.create_connection((target_host, target_port), timeout=15)
    transport = paramiko.Transport(sock)
    transport.set_keepalive(30)
    transport.start_client()
    
    # Try password auth first
    try:
        transport.auth_password(user, passwd)
    except paramiko.ssh_exception.BadAuthenticationType:
        # Password not allowed, try keyboard-interactive
        transport.auth_interactive(user, kbdint_handler)
    except paramiko.ssh_exception.AuthenticationException:
        # Wrong password, try keyboard-interactive as fallback
        transport.auth_interactive(user, kbdint_handler)
    
    # Wrap in SSHClient for convenience
    c = paramiko.SSHClient()
    c._transport = transport
    return c


def run(cmd: str, ignore: bool = False):
    """Run a remote command; return (rc, stdout, stderr)."""
    c = connect()
    try:
        _in, out, err = c.exec_command(cmd, timeout=None, get_pty=False)
        so = out.read().decode(errors="replace")
        se = err.read().decode(errors="replace")
        rc = out.channel.recv_exit_status()
        if rc and not ignore:
            print(f"remote exit {rc}: {cmd}", file=sys.stderr)
        return rc, so, se
    finally:
        c.close()


def put(local: str, remote: str):
    c = connect()
    try:
        c.open_sftp().put(local, remote)
    finally:
        c.close()


def get(remote: str, local: str):
    c = connect()
    try:
        c.open_sftp().get(remote, local)
    finally:
        c.close()


def wait_ssh(host: str, port: int, timeout: int) -> bool:
    """True once a real SSH- banner arrives (TCP open alone is not enough)."""
    import time

    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            with socket.create_connection((host, port), timeout=3) as s:
                s.settimeout(3)
                banner = s.recv(64)
                if banner.startswith(b"SSH-"):
                    return True
        except OSError:
            pass
        time.sleep(2)
    return False


def _qemu_exe():
    from shutil import which

    exe = which("qemu-system-x86_64")
    if exe:
        return exe
    for c in (
        r"C:\Program Files\qemu\qemu-system-x86_64.exe",
        os.path.expandvars(r"%LOCALAPPDATA%\Programs\QEMU\qemu-system-x86_64.exe"),
    ):
        if os.path.exists(c):
            return c
    return None


def bring_up_qemu(opts: dict):
    """
    Start a QEMU guest with user-mode SSH forwarding.

    opts keys: disk, machine, accel, memory, cpus, drive, nic, port, timeout.
    Returns (host, port, proc). Raises RuntimeError with a short reason.
    """
    exe = _qemu_exe()
    if not exe:
        raise RuntimeError("qemu-system-x86_64 not found (install QEMU)")
    disk = os.path.abspath(opts.get("disk", ""))
    if not os.path.isfile(disk):
        raise RuntimeError(f"QEMU disk not found: {disk}")
    ext = os.path.splitext(disk)[1].lower()
    if ext == ".vmdk":
        from shutil import which

        qcow2 = os.path.splitext(disk)[0] + ".qemu.qcow2"
        if not os.path.isfile(qcow2) or os.path.getmtime(disk) > os.path.getmtime(qcow2):
            img = which("qemu-img") or os.path.join(os.path.dirname(exe), "qemu-img.exe")
            if not os.path.isfile(img):
                raise RuntimeError("qemu-img not found (needed for .vmdk)")
            subprocess.run([img, "convert", "-O", "qcow2", disk, qcow2], check=True)
        disk = qcow2
    elif ext != ".qcow2":
        raise RuntimeError(f"QEMU disk must be .qcow2 or .vmdk (got {ext})")

    port = int(opts.get("port", 2222))
    args = [
        exe,
        "-machine", opts.get("machine", "pc-i440fx-8.2"),
        "-accel", opts.get("accel", "tcg"),
        "-m", str(opts.get("memory", 2048)),
        "-smp", str(opts.get("cpus", 2)),
        "-drive", f"file={disk},format=qcow2,if={opts.get('drive', 'ide')}",
        "-netdev", f"user,id=net0,hostfwd=tcp::{port}-:22",
        "-device", f"{opts.get('nic', 'e1000')},netdev=net0",
        "-display", "none",
        "-serial", f"file:{os.path.join(os.environ.get('TEMP', '/tmp'), 'qsentinel-run', 'qemu-serial.log')}",
    ]
    proc = subprocess.Popen(
        args,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if not wait_ssh("127.0.0.1", port, int(opts.get("timeout", 240))):
        stop_qemu(proc)
        raise RuntimeError(f"no SSH banner on 127.0.0.1:{port} within {opts.get('timeout', 240)}s")
    return "127.0.0.1", port, proc


def stop_qemu(proc):
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def fallback_banner(reason: str):
    """Return plain 7-bit ASCII banner lines describing a QEMU fallback."""
    clean = re.sub(r"[^\x20-\x7E]", " ", str(reason))[:52]
    return [
        "+--------------------------------------------------------------+",
        "| QEMU target unavailable - falling back to VMware/direct.     |",
        f"| reason: {clean:<52} |",
        "+--------------------------------------------------------------+",
    ]
