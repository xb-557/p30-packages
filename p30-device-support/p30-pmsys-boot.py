#!/usr/bin/env python3
"""Boot P30 PMSYS (CM4: SensorHub + GNSS) via Trusty kernelbootcp + remoteproc."""
import fcntl
import hashlib
import os
import select
import struct
import subprocess
import sys
import time
from pathlib import Path

TIPC_IOC_CONNECT = 0x40087280
KBC_PORT = b"com.android.trusty.kernelbootcp\x00"
KBC_CMD_VERIFY_ALL = 0
KBC_CMD_UNLOCK_DDR = 2
PM_SYS_PATH = Path("/usr/lib/firmware/sprd/pm_sys.bin")
PM_SYS_ADDR = 0x88040000
PM_SYS_MAPLEN = 0x200000
PM_SYS_FLAG = 0x15  # 21: matches Android TrustOS log for pm_sys


def find_pmsys_rproc():
    base = Path("/sys/class/remoteproc")
    for p in sorted(base.glob("remoteproc*")):
        if (p / "name").read_text().strip() == "pmsys":
            return p
    raise RuntimeError("pmsys remoteproc not found")


def build_kbc_table(footer64: bytes) -> bytes:
    assert len(footer64) == 64
    # 4 entries x 112 bytes = 448 bytes; entry 3 is pm_sys.
    # Each entry: u64 addr, u32 len, u32 maplen, u8 footer[64], char name[32].
    entry3 = struct.pack("<QII", PM_SYS_ADDR, PM_SYS_MAPLEN, PM_SYS_MAPLEN)
    entry3 += footer64 + b"pm_sys".ljust(32, b"\x00")
    assert len(entry3) == 112
    # Offset 448: u32 flag, u32 is_packed, 8 bytes padding -> total 464 bytes.
    table = b"\x00" * (112 * 3) + entry3 + struct.pack("<IIII", PM_SYS_FLAG, 0, 0, 0)
    assert len(table) == 464
    return table


def tipc_kbc_call(cmd: int, table: bytes) -> int:
    fd = os.open("/dev/trusty-ipc-dev0", os.O_RDWR)
    try:
        # TIPC_IOC_CONNECT takes a const char* pointer to the port name.
        buf = bytearray(KBC_PORT)
        # In Linux ioctl with _IOW('r', 0x80, char *), arg is pointer to string!
        # fcntl.ioctl passes buffer address when given a bytearray/bytes!
        fcntl.ioctl(fd, TIPC_IOC_CONNECT, buf)
        msg = struct.pack("<I", cmd) + table
        n = os.write(fd, msg)
        if n != len(msg):
            raise RuntimeError(f"short write {n}/{len(msg)}")
        if not select.select([fd], [], [], 10)[0]:
            raise TimeoutError(f"kernelbootcp command {cmd} did not reply")
        rsp = os.read(fd, 16)
        if len(rsp) < 4:
            raise RuntimeError(f"short reply {len(rsp)}")
        rcmd = struct.unpack_from("<I", rsp, 0)[0]
        if rcmd != (cmd | 1):
            raise RuntimeError(f"unexpected reply cmd {rcmd:#x} for {cmd:#x}")
        if len(rsp) != 4:
            raise RuntimeError(f"unexpected kernelbootcp payload of {len(rsp)-4} bytes")
        return len(rsp) - 4
    finally:
        os.close(fd)


def main():
    if not os.path.exists("/dev/trusty-ipc-dev0"):
        sys.exit("ERROR: /dev/trusty-ipc-dev0 missing")
    pm = PM_SYS_PATH.read_bytes()
    if len(pm) != 0x100000 or pm[-64:-60] != b"AVBf":
        sys.exit(f"ERROR: invalid {PM_SYS_PATH} (len={len(pm):#x}, magic={pm[-64:-60]!r})")
    if hashlib.sha256(pm).hexdigest() != "153eef03913a14207bf6a1e4df39ac021a2e7240d1830f77e5595b8591929665":
        sys.exit("unexpected signed PM image")
    boot = PM_SYS_PATH.with_name("pm_bootcode.bin").read_bytes()
    if hashlib.sha256(boot).hexdigest() != "78726d33081e908c6b8a05ad6a9725bffe10fa71aff697c9741742e907049e44":
        sys.exit("unexpected CM4 bootcode")
    rproc = find_pmsys_rproc()
    state_p = rproc / "state"
    trusty_param = Path("/sys/module/sprd_pmsys/parameters/p30_trusty")

    state = state_p.read_text().strip()
    if state == "running":
        print("PMSYS running; checking SensorHub without restarting CM4")
        if not has_shub_accel():
            ensure_shub_accel(rproc)
        return
    if state != "offline" or trusty_param.read_text().strip() != "N":
        sys.exit("PMSYS is not in its initial state; do not retry in this boot")
    if not any("13 Edge" in line and line.endswith("trusty")
               for line in Path("/proc/interrupts").read_text(errors="replace").splitlines()):
        sys.exit("Trusty SGI 13 missing")
    # A timeout can leave the secure service waiting. One attempt per boot.
    with open("/run/p30-pmsys-attempt", "x"):
        pass
    # Pin to CPU 0 so TrustOS 50 ms CNTPS timer wakeup is reliable (CPU 1 can stall).
    os.sched_setaffinity(0, {0})
    # Hold CPU latency QoS only for the Trusty transaction. Closing the fd
    # releases the constraint even on failure or process termination.
    with open("/dev/cpu_dma_latency", "r+b", buffering=0) as qos:
        if qos.write(struct.pack("=i", 1)) != 4:
            sys.exit("short CPU latency QoS write")
        start(pm[-64:], rproc, trusty_param)
    ensure_shub_accel(rproc)


def has_shub_accel() -> bool:
    for p in Path("/sys/bus/iio/devices").glob("iio:device*/name"):
        try:
            if p.read_text().strip() == "sprd-shub-accel":
                return True
        except OSError:
            pass
    return False


def ensure_shub_accel(rproc: Path) -> None:
    for _ in range(25):
        if has_shub_accel():
            break
        time.sleep(0.2)
    else:
        open_attr = rproc / f"{rproc.name}:sipc" / "p30_shub_open"
        dev_name = f"{rproc.name}:sipc.4.sbuf.shub_main.0.0"
        drv_dir = Path("/sys/bus/rpmsg/drivers/sprd-shub")
        if open_attr.exists():
            try:
                open_attr.write_text("recover\n")
                print("4) Triggered SIPC ch4 recover")
            except OSError as exc:
                print(f"4) SIPC ch4 recover skipped: {exc}")
            time.sleep(0.5)
            if drv_dir.exists() and not (drv_dir / dev_name).exists():
                try:
                    (drv_dir / "bind").write_text(dev_name + "\n")
                    print(f"5) Rebound sprd-shub ({dev_name})")
                except OSError as exc:
                    print(f"5) sprd-shub bind skipped: {exc}")
        # The RPMsg driver can bind before CM4 answers GET_FWVERSION.
        # A bound endpoint alone does not imply that IIO was registered.
        for attempt in range(30):
            if has_shub_accel():
                break
            if attempt == 12 and open_attr.exists():
                endpoint = drv_dir / dev_name
                if (endpoint.is_symlink() and not has_shub_accel()
                        and not any(endpoint.glob("sprd-shub-accel.*"))):
                    try:
                        (drv_dir / "unbind").write_text(dev_name + "\n")
                        (drv_dir / "bind").write_text(dev_name + "\n")
                        print("6) Reprobed silent SensorHub endpoint once")
                    except OSError as exc:
                        print(f"WARN: SensorHub reprobe failed: {exc}")
            time.sleep(0.2)
    # CM4 can send OPEN for pm_gnss without completing SBUF_INIT. The
    # kernel rejects recover7 when already initialized or force-closed.
    open_attr = rproc / f"{rproc.name}:sipc" / "p30_shub_open"
    if open_attr.exists():
        try:
            open_attr.write_text("recover7\n")
            print("Requested GNSS channel 7 handshake")
        except OSError as exc:
            print(f"GNSS handshake skipped: {exc}")
    if has_shub_accel():
        print("OK: sprd-shub-accel registered; restarting iio-sensor-proxy")
        # The IIO device can appear before udev has tagged its scan elements.
        # A D-Bus service may start successfully and then exit with no sensor.
        for attempt in range(3):
            subprocess.run(["udevadm", "settle", "--timeout=2"], check=False)
            subprocess.run(["systemctl", "restart", "iio-sensor-proxy"], check=False)
            time.sleep(1)
            if subprocess.run(["systemctl", "is-active", "--quiet",
                               "iio-sensor-proxy"]).returncode == 0:
                break
        else:
            print("WARN: iio-sensor-proxy did not stay active")
    else:
        print("WARN: sprd-shub-accel not found yet; check dmesg")


def start(footer, rproc, trusty_param):
    state_p = rproc / "state"
    # Keep CPU0 out of deep power-down (cpu-pd-lit) so EL1-S CNTPS fires reliably
    # during Trusty's 50 ms CM4 stop/start sleeps.
    qos_fd = None
    try:
        qos_fd = os.open("/dev/cpu_dma_latency", os.O_WRONLY)
        os.write(qos_fd, struct.pack("<i", 0))
    except OSError as exc:
        print(f"WARN: cpu_dma_latency unavailable: {exc}")

    try:
        # 1. Unlock DDR & stop CM4 in TrustOS
        unlock_table = b"\x00" * 448 + struct.pack("<IIII", PM_SYS_FLAG, 0, 0, 0)
        print("1) Trusty KERNEL_BOOTCP_UNLOCK_DDR...")
        r = tipc_kbc_call(KBC_CMD_UNLOCK_DDR, unlock_table)
        print(f"   UNLOCK_DDR ok (payload={r})")

        # 2. Load pm_bootcode.bin (0x62010000) & pm_sys.bin (0x88040000) + register SIPC
        trusty_param.write_text("1\n")
        print(f"2) Starting {rproc.name} (load firmware + register SIPC)...")
        state_p.write_text("start\n")
        time.sleep(0.1)
        print(f"   rproc state={state_p.read_text().strip()}")

        # 3. Verify pm_sys AVB & release CM4 in TrustOS (kbc_start_cp)
        verify_table = build_kbc_table(footer)
        print("3) Trusty KERNEL_BOOTCP_VERIFY_ALL...")
        r = tipc_kbc_call(KBC_CMD_VERIFY_ALL, verify_table)
        print(f"   VERIFY_ALL acknowledged (payload={r}); check RPMsg and IIO separately")
    finally:
        if qos_fd is not None:
            os.close(qos_fd)


if __name__ == "__main__":
    main()
