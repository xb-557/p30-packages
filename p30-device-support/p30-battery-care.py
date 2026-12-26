#!/usr/bin/env python3
"""Teclast P30 (BQ25601 NVDC) hardware bypass charging & battery care daemon.

Uses only the standard kernel sysfs interface:
  /sys/class/power_supply/bq256xx-charger/charge_type ("N/A" <-> "Fast")
which toggles BQ25601 REG01[4] (CHG_CONFIG) without modifying any voltage or
current hardware limits. When inhibited ("N/A"), VBUS powers VSYS directly
(NVDC power path) while the battery sits idle (~0 mA), and BATFET stays
enabled for seamless supplement/unplug transition.
"""
import argparse
import os
import signal
import sys
import time
from pathlib import Path

CFG_PATH = Path("/etc/p30/battery-care.conf")
STATE_PATH = Path("/run/p30-battery-care.state")
CHG_DIR = Path("/sys/class/power_supply/bq256xx-charger")
FGU_DIR = Path("/sys/class/power_supply/sc27xx-fgu")

DEFAULTS = {
    "MODE": "conservation",
    "START_PCT": 60,
    "STOP_PCT": 80,
    "EMERGENCY_PCT": 20,
    "MAX_TEMP_C": 42,
    "RESUME_TEMP_C": 38,
    "POLL_SEC": 10,
}

RUNNING = True


def _stop_handler(signum, frame):
    global RUNNING
    RUNNING = False


def read_text(path: Path, default: str = "") -> str:
    try:
        return path.read_text(encoding="utf-8").strip()
    except OSError:
        return default


def read_int(path: Path, default=None):
    s = read_text(path)
    try:
        return int(s)
    except ValueError:
        return default


def load_config() -> dict:
    cfg = dict(DEFAULTS)
    if not CFG_PATH.is_file():
        return cfg
    for raw in CFG_PATH.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        k, v = line.split("=", 1)
        k = k.strip().upper()
        v = v.strip().strip('"').strip("'")
        if k == "MODE" and v in ("conservation", "bypass", "full"):
            cfg[k] = v
        elif k in ("START_PCT", "STOP_PCT", "EMERGENCY_PCT", "MAX_TEMP_C", "RESUME_TEMP_C", "POLL_SEC"):
            try:
                cfg[k] = int(v)
            except ValueError:
                pass
    # Sanity clamp thresholds
    cfg["START_PCT"] = max(10, min(90, cfg["START_PCT"]))
    cfg["STOP_PCT"] = max(cfg["START_PCT"] + 5, min(98, cfg["STOP_PCT"]))
    cfg["EMERGENCY_PCT"] = max(5, min(40, cfg["EMERGENCY_PCT"]))
    cfg["POLL_SEC"] = max(2, min(60, cfg["POLL_SEC"]))
    if cfg["RESUME_TEMP_C"] >= cfg["MAX_TEMP_C"]:
        cfg["RESUME_TEMP_C"] = cfg["MAX_TEMP_C"] - 3
    return cfg


def read_telemetry() -> dict:
    cap = read_int(FGU_DIR / "capacity")
    vol_uv = read_int(FGU_DIR / "voltage_now")
    cur_ua = read_int(FGU_DIR / "current_now")
    temp_decideg = read_int(FGU_DIR / "temp")
    chg_online = read_int(CHG_DIR / "online", 0)
    chg_status = read_text(CHG_DIR / "status", "Unknown")
    chg_type = read_text(CHG_DIR / "charge_type", "Unknown")
    fgu_status = read_text(FGU_DIR / "status", "Unknown")
    iin_ua = read_int(CHG_DIR / "input_current_limit")
    return {
        "capacity": cap,
        "voltage_mv": None if vol_uv is None else vol_uv / 1000.0,
        "current_ma": None if cur_ua is None else cur_ua / 1000.0,
        "temp_c": None if temp_decideg is None else temp_decideg / 10.0,
        "online": chg_online,
        "chg_status": chg_status,
        "chg_type": chg_type,
        "fgu_status": fgu_status,
        "iin_ma": None if iin_ua is None else iin_ua / 1000.0,
    }


def has_charge_behaviour() -> bool:
    return (FGU_DIR / "charge_behaviour").is_file()


def is_inhibit_active() -> bool:
    if has_charge_behaviour():
        beh = read_text(FGU_DIR / "charge_behaviour")
        return "[inhibit-charge]" in beh
    return read_text(CHG_DIR / "charge_type") == "N/A"


def set_charge_enabled(enable: bool) -> bool:
    if has_charge_behaviour():
        target = "auto" if enable else "inhibit-charge"
        cur_inhibit = is_inhibit_active()
        if (not enable and cur_inhibit) or (enable and not cur_inhibit):
            return True
        try:
            (FGU_DIR / "charge_behaviour").write_text(target + "\n", encoding="utf-8")
            return True
        except OSError as exc:
            print(f"WARN: failed to set charge_behaviour={target}: {exc}", file=sys.stderr, flush=True)
            return False

    target = "Fast" if enable else "N/A"
    cur = read_text(CHG_DIR / "charge_type")
    if (not enable and cur == "N/A") or (enable and cur in ("Fast", "Trickle")):
        return True
    try:
        (CHG_DIR / "charge_type").write_text(target + "\n", encoding="utf-8")
        return True
    except OSError as exc:
        print(f"WARN: failed to set charge_type={target}: {exc}", file=sys.stderr, flush=True)
        return False


def compute_decision(cfg: dict, tel: dict, prev_inhibit: bool, prev_thermal: bool):
    """Return (want_inhibit, thermal_inhibit, reason)."""
    cap = tel["capacity"]
    temp_c = tel["temp_c"]
    mode = cfg["MODE"]

    thermal = prev_thermal
    if temp_c is not None:
        if temp_c >= cfg["MAX_TEMP_C"]:
            thermal = True
        elif temp_c <= cfg["RESUME_TEMP_C"]:
            thermal = False

    if thermal:
        return True, True, f"thermal-guard ({temp_c:.1f}C >= {cfg['MAX_TEMP_C']}C)"

    if mode == "full":
        return False, False, "mode=full"

    if cap is None:
        return False, False, "capacity-unknown-fail-open"

    if mode == "bypass":
        if cap <= cfg["EMERGENCY_PCT"]:
            return False, False, f"bypass-emergency ({cap}% <= {cfg['EMERGENCY_PCT']}%)"
        if prev_inhibit or cap >= cfg["EMERGENCY_PCT"] + 5:
            return True, False, f"bypass-active ({cap}%)"
        return False, False, f"bypass-recovering ({cap}%)"

    # mode == "conservation" (hysteresis START_PCT .. STOP_PCT)
    if cap >= cfg["STOP_PCT"]:
        return True, False, f"conservation-bypass ({cap}% >= {cfg['STOP_PCT']}%)"
    if cap <= cfg["START_PCT"]:
        return False, False, f"conservation-charge ({cap}% <= {cfg['START_PCT']}%)"
    if prev_inhibit:
        return True, False, f"conservation-hold-bypass ({cap}% in {cfg['START_PCT']}..{cfg['STOP_PCT']}%)"
    return False, False, f"conservation-charging ({cap}% < {cfg['STOP_PCT']}%)"


def write_state(cfg: dict, tel: dict, inhibit: bool, reason: str):
    lines = [
        f"mode={cfg['MODE']}",
        f"window={cfg['START_PCT']}..{cfg['STOP_PCT']}%",
        f"inhibit={'yes' if inhibit else 'no'}",
        f"reason={reason}",
        f"online={tel['online']}",
        f"capacity={tel['capacity']}",
        f"voltage_mv={tel['voltage_mv']}",
        f"current_ma={tel['current_ma']}",
        f"temp_c={tel['temp_c']}",
        f"chg_status={tel['chg_status']}",
        f"chg_type={tel['chg_type']}",
        f"iin_ma={tel['iin_ma']}",
    ]
    try:
        STATE_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8")
    except OSError:
        pass


def run_daemon(once: bool = False):
    signal.signal(signal.SIGTERM, _stop_handler)
    signal.signal(signal.SIGINT, _stop_handler)

    inhibit = False
    thermal = False
    last_reason = None

    while RUNNING:
        cfg = load_config()
        tel = read_telemetry()
        want_inhibit, thermal, reason = compute_decision(cfg, tel, inhibit, thermal)

        if tel["online"]:
            set_charge_enabled(not want_inhibit)
        else:
            # Unplugged: leave CHG_CONFIG enabled if mode=full or below stop threshold,
            # or keep inhibited if already above STOP_PCT so re-plugging enters bypass immediately.
            set_charge_enabled(not want_inhibit)

        inhibit = want_inhibit
        tel_after = read_telemetry()
        write_state(cfg, tel_after, inhibit, reason)

        if reason != last_reason:
            print(
                f"p30-battery-care: {reason} | online={tel_after['online']} "
                f"cap={tel_after['capacity']}% v={tel_after['voltage_mv']}mV "
                f"i={tel_after['current_ma']}mA t={tel_after['temp_c']}C "
                f"chg={tel_after['chg_status']}/{tel_after['chg_type']}",
                flush=True,
            )
            last_reason = reason

        if once:
            break
        for _ in range(cfg["POLL_SEC"]):
            if not RUNNING:
                break
            time.sleep(1)


def update_mode(new_mode: str, start_pct=None, stop_pct=None):
    lines = CFG_PATH.read_text(encoding="utf-8").splitlines() if CFG_PATH.is_file() else []
    updates = {"MODE": new_mode}
    if start_pct is not None:
        updates["START_PCT"] = str(start_pct)
    if stop_pct is not None:
        updates["STOP_PCT"] = str(stop_pct)

    seen = set()
    out = []
    for raw in lines:
        s = raw.strip()
        if s and not s.startswith("#") and "=" in s:
            k = s.split("=", 1)[0].strip().upper()
            if k in updates:
                out.append(f"{k}={updates[k]}")
                seen.add(k)
                continue
        out.append(raw)
    for k, v in updates.items():
        if k not in seen:
            out.append(f"{k}={v}")

    CFG_PATH.parent.mkdir(parents=True, exist_ok=True)
    CFG_PATH.write_text("\n".join(out) + "\n", encoding="utf-8")
    run_daemon(once=True)


def show_status():
    cfg = load_config()
    tel = read_telemetry()
    inhibit = is_inhibit_active()
    beh = read_text(FGU_DIR / "charge_behaviour") if has_charge_behaviour() else "n/a"
    print(f"Mode          : {cfg['MODE']} (window {cfg['START_PCT']}%..{cfg['STOP_PCT']}%, thermal {cfg['MAX_TEMP_C']}C/{cfg['RESUME_TEMP_C']}C)")
    print(f"Bypass active : {'YES (CHG_CONFIG=0, USB->VSYS direct)' if inhibit else 'NO (normal charging enabled)'}")
    print(f"Battery ABI   : charge_behaviour={beh}")
    print(f"USB Online    : {tel['online']} (input limit: {tel['iin_ma']} mA)")
    print(f"Battery       : {tel['capacity']}% | {tel['voltage_mv']} mV | {tel['current_ma']} mA | {tel['temp_c']} C")
    print(f"Charger       : status={tel['chg_status']} charge_type={tel['chg_type']} fgu={tel['fgu_status']}")


def main():
    p = argparse.ArgumentParser(description="Teclast P30 hardware bypass charging & battery care")
    sub = p.add_subparsers(dest="cmd")
    sub.add_parser("daemon", help="Run continuous battery-care daemon")
    sub.add_parser("once", help="Evaluate policy once and exit")
    sub.add_parser("status", help="Show current battery & bypass status")
    p_cons = sub.add_parser("conservation", help="Enable conservation bypass mode (default 60..80%%)")
    p_cons.add_argument("--start", type=int, default=None)
    p_cons.add_argument("--stop", type=int, default=None)
    sub.add_parser("bypass", help="Enable pure USB bypass mode (inhibit charge above emergency 20%%)")
    sub.add_parser("full", help="Allow normal 100%% charging")

    args = p.parse_args()
    if args.cmd == "daemon":
        run_daemon(once=False)
    elif args.cmd == "once":
        run_daemon(once=True)
    elif args.cmd == "conservation":
        update_mode("conservation", args.start, args.stop)
    elif args.cmd == "bypass":
        update_mode("bypass")
    elif args.cmd == "full":
        update_mode("full")
    else:
        show_status()


if __name__ == "__main__":
    main()
