# QEMU target support

Run QSentinel against an **emulated** QNX 8.0 x86_64 guest instead of a
VMware VM or physical board. The pipeline (build → deploy → learn →
monitor → dashboard) is identical — only how the target is provided
changes.

| Mode | Target | SSH endpoint used by the tools |
|---|---|---|
| VMware / physical (default) | your QNX VM/board | `<target-ip>:22` |
| QEMU (`-UseQemu`) | emulated guest, booted by the script | `127.0.0.1:2222` → guest `:22` (user-mode forwarding) |

## 1. Install QEMU on the host

QEMU is **not** part of QNX SDP. Install it separately (GPL):

```powershell
winget install -e --id SoftwareFreedomConservancy.QEMU
qemu-system-x86_64 --version
```

`qemu-img` (used for `.vmdk` conversion) ships in the same install.

## 2. Provide a QNX guest disk image

The image itself is **never committed** (size + QNX licensing) — build or
convert it locally. It must contain a bootable QNX 8.0 x86_64 image with
`sshd` running (and `procnto-smp-instr` if you want the trace path).

Options, easiest first:

1. **Convert an existing VMware/VirtualBox disk** (script does this for
   you, cached as `<name>.qemu.qcow2` next to the source):

   ```powershell
   qemu-img convert -O qcow2 disk-vmware.vmdk qnx.qcow2
   ```

2. **Build a fresh `.qcow2`** from SDP build files with drivers for
   QEMU's virtual hardware (storage + NIC) in the startup scripts.

Either way, delete/regenerate the `.qemu.qcow2` cache to get a pristine
guest (its disk persists guest writes, e.g. `/data/tmp/qs/`).

## 3. Run

```powershell
# From the repo root — QEMU guest, dashboard at the end:
.\Run-QSentinel.ps1 -UseQemu -QemuDisk .\qemu\qnx.qcow2

# Terminal alerts instead of the dashboard, plus simulators:
.\Run-QSentinel.ps1 -UseQemu -QemuDisk .\path\to\disk.vmdk -HostMode Watch -WithSimulators

# Just boot the guest (no pipeline), SSH forwarding only:
qemu-system-x86_64 -m 2048 -smp 2 `
  -drive file=qnx.qcow2,format=qcow2,if=ide `
  -netdev user,id=net0,hostfwd=tcp::2222-:22 `
  -device e1000,netdev=net0 -nographic
# then: ssh -p 2222 root@127.0.0.1
```

The script starts QEMU, waits (up to `-QemuBootTimeoutSec`, default
240 s) for guest SSH, runs the normal pipeline against
`127.0.0.1:2222`, and **stops QEMU when the script exits**.

### QEMU switches

| Switch | Default | Meaning |
|---|---|---|
| `-UseQemu` | off | boot QEMU target instead of direct-IP target |
| `-QemuDisk` | — (required) | `.qcow2` image, or `.vmdk` (auto-converted) |
| `-QemuDrive` | `ide` | guest disk interface: `ide` or `virtio` |
| `-QemuNic` | `e1000` | guest NIC device: `e1000`, `virtio-net-pci`, or `vmxnet3` (for images built for VMware — e.g. `io-sock -d vmx`; QEMU emulates vmxnet3) |
| `-QemuMemoryMB` / `-QemuCpus` | `2048` / `2` | guest RAM / vCPUs |
| `-QemuPort` | `2222` | host port forwarded to guest SSH |
| `-QemuBootTimeoutSec` | `240` | max wait for guest SSH |
| `-QemuAccel` | `tcg` | `tcg` (software emulation, always works) or `whpx` (Windows Hypervisor Platform — much faster, needs the WHPX Windows feature) |
| `-QemuMachine` | `pc-i440fx-8.2` | QEMU machine type. `mkqnximage` images target i440FX; QEMU 10+ defaults to Q35, which can break the QNX bootloader. |

## Known limitation on this host (QEMU 11.1 + QNX 8.0)

The SDP-built `qemu-qnx-x86_64` image (`output/disk-qemu`)
**does not finish booting** under the installed QEMU 11.1.0: SeaBIOS
prints `Booting from Hard Disk...` then `QNX v1.2d Boot Loader:
qnx_sdp.ifs ..` and stops (no login, no SSH). Verified with TCG and
WHPX, Q35 and `pc-i440fx-8.x`, raw disk and converted qcow2, and direct
`-kernel ifs.bin` multiboot — always the same stall. The same image
boots fine in VMware, so this is a boot-loader/QEMU-version
compatibility issue rather than missing guest drivers or a pipeline
bug. The pipeline's QEMU branch is complete: with a QEMU image whose
boot loader works (e.g. one built against the QEMU version you run,
or an older QEMU matching the SDP's tooling), it will wait for a real
SSH banner and run the full deploy/learn/monitor flow automatically.

## Automatic VMware fallback

QEMU is never allowed to obstruct the working pipeline. In both the linear
script and the TUI, any QEMU bring-up failure (binary/disk missing,
conversion failure, early exit, boot timeout, no SSH banner) stops the
guest, prints a plain-ASCII warning, and continues against the
VMware/direct target (`QS_TARGET_HOST:QS_TARGET_PORT`). In the linear
script use `-NoFallback` for strict abort (CI).

The TUI reads `QS_QEMU_DISK`, `QS_QEMU_MACHINE`, `QS_QEMU_ACCEL`,
`QS_QEMU_DRIVE`, `QS_QEMU_NIC`, `QS_QEMU_PORT`, `QS_QEMU_RAM`,
`QS_QEMU_CPUS`, `QS_QEMU_TIMEOUT`, and `QS_QEMU_ENABLED`; all have the
same defaults as the script's `-Qemu*` switches.

## Troubleshooting

- **SSH never comes up** — most likely the guest image lacks the driver
  for the emulated device you picked. Check the boot log at
  `%TEMP%\qsentinel-run\qemu-serial.log` (may be empty if the image's
  console is VGA-only — the script waits for a real SSH banner, which is
  the authoritative signal), then try the other
  combination: `-QemuDrive virtio -QemuNic virtio-net-pci`
  (defaults `ide`+`e1000` match typical x86 images built around
  `devb-eide`). **Converted VMware images** usually need
  `-QemuNic vmxnet3` (their `io-sock -d vmx` driver only drives
  vmxnet3) with the default `-QemuDrive ide`.
- **Slow boot** — on Windows QEMU runs under TCG emulation (no KVM);
  give it the full boot timeout, and try `-QemuAccel whpx` if your
  machine supports it (some images' bootloaders stall under TCG).
- **Old state in the guest** — the `.qcow2` persists; delete the
  `<name>.qemu.qcow2` cache (for `.vmdk` inputs) or use a fresh image
  copy for a clean baseline.
- **Port 2222 already in use** — pick another with `-QemuPort`.
