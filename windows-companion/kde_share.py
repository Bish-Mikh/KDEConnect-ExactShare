import json
import os
import pathlib
import re
import subprocess
import sys
import threading
import time
import zipfile

ROOT = pathlib.Path(r"E:\Tools\Legacy\kdeconnect_clipboard_standalone")
DBUS_ADDR_FILE = ROOT / "dbus.addr"
DBUS_EXE = ROOT / "dbus-daemon.exe"
KDE_DAEMON = ROOT / "kdeconnectd.exe"
KDE_CLI = ROOT / "kdeconnect-cli.exe"
TMP_SEND_DIR = ROOT / "_tmp_send"
KDE_CFG_DIR = pathlib.Path(os.environ["LOCALAPPDATA"]) / "kdeconnect"
PICKER_PS1 = ROOT / "kde_picker.ps1"
CREATE_NO_WINDOW = 0x08000000

SHARE_ONLY_PLUGINS = """[Plugins]
kdeconnect_batteryEnabled=false
kdeconnect_clipboardEnabled=false
kdeconnect_connectivity_reportEnabled=false
kdeconnect_contactsEnabled=false
kdeconnect_findmyphoneEnabled=false
kdeconnect_findthisdeviceEnabled=false
kdeconnect_lockdeviceEnabled=false
kdeconnect_mousepadEnabled=false
kdeconnect_mpriscontrolEnabled=false
kdeconnect_mprisremoteEnabled=false
kdeconnect_notificationsEnabled=false
kdeconnect_pausemusicEnabled=false
kdeconnect_pingEnabled=false
kdeconnect_presenterEnabled=false
kdeconnect_remotecommandsEnabled=false
kdeconnect_remotekeyboardEnabled=false
kdeconnect_remotesystemvolumeEnabled=false
kdeconnect_runcommandEnabled=false
kdeconnect_sftpEnabled=false
kdeconnect_shareEnabled=true
kdeconnect_systemvolumeEnabled=false
kdeconnect_telephonyEnabled=false
"""


def _is_running(exe_name: str) -> bool:
    r = subprocess.run(
        ["tasklist", "/FI", f"IMAGENAME eq {exe_name}", "/NH"],
        capture_output=True, text=True, creationflags=CREATE_NO_WINDOW
    )
    return exe_name.lower() in r.stdout.lower()


def _base_env() -> dict:
    env = os.environ.copy()
    env["XDG_DATA_DIRS"] = str(ROOT / "bin" / "data")
    env["PATH"] = str(ROOT) + os.pathsep + env.get("PATH", "")
    if DBUS_ADDR_FILE.exists():
        addr = DBUS_ADDR_FILE.read_text(encoding="utf-8", errors="ignore").strip()
        if addr:
            env["DBUS_SESSION_BUS_ADDRESS"] = addr
    return env


def sync_tailscale_custom_devices() -> bool:
    try:
        r = subprocess.run(
            ["tailscale", "status", "--json"],
            capture_output=True, text=True, timeout=4, creationflags=CREATE_NO_WINDOW
        )
        if r.returncode != 0 or not r.stdout.strip():
            return False
        data = json.loads(r.stdout)
        ips = []
        for peer in (data.get("Peer") or {}).values():
            for ip in (peer.get("TailscaleIPs") or []):
                if "." in ip and ip not in ips:
                    ips.append(ip)
                    break
        if not ips:
            return False
        cfg_path = KDE_CFG_DIR / "config"
        lines = cfg_path.read_text(encoding="utf-8").splitlines() if cfg_path.exists() else ["[General]"]
        val = "customDevices=" + ",".join(ips)
        new_lines, found = [], False
        for line in lines:
            if line.strip().startswith("customDevices="):
                new_lines.append(val)
                found = True
            else:
                new_lines.append(line)
        if not found:
            new_lines.append(val)
        new_text = "\n".join(new_lines) + "\n"
        if not cfg_path.exists() or cfg_path.read_text(encoding="utf-8") != new_text:
            cfg_path.write_text(new_text, encoding="utf-8")
            return True
    except Exception:
        pass
    return False


def enforce_share_only_plugins():
    td_file = KDE_CFG_DIR / "trusted_devices"
    if not td_file.exists():
        return
    for raw in td_file.read_text(encoding="utf-8", errors="ignore").splitlines():
        m = re.match(r"^\[([^\]]+)\]$", raw.strip())
        if m:
            dev_id = m.group(1).strip()
            dev_cfg = KDE_CFG_DIR / dev_id / "config"
            if not dev_cfg.exists() or "kdeconnect_clipboardEnabled=false" not in dev_cfg.read_text(encoding="utf-8", errors="ignore"):
                dev_cfg.parent.mkdir(parents=True, exist_ok=True)
                dev_cfg.write_text(SHARE_ONLY_PLUGINS, encoding="utf-8")


def ensure_daemon_running(force_refresh: bool = False) -> dict:
    need_dbus = not _is_running("dbus-daemon.exe")
    need_kde = not _is_running("kdeconnectd.exe")

    if need_dbus:
        subprocess.run(["taskkill", "/F", "/IM", "kdeconnectd.exe"], capture_output=True, creationflags=CREATE_NO_WINDOW)
        need_kde = True
        with open(DBUS_ADDR_FILE, "w", encoding="utf-8") as f:
            subprocess.Popen(
                [str(DBUS_EXE), "--session", "--print-address"],
                stdout=f, stderr=subprocess.DEVNULL,
                cwd=str(ROOT), creationflags=CREATE_NO_WINDOW
            )
        for _ in range(30):
            time.sleep(0.15)
            if DBUS_ADDR_FILE.exists() and DBUS_ADDR_FILE.read_text(encoding="utf-8", errors="ignore").strip():
                break

    env = _base_env()
    if need_kde:
        subprocess.Popen(
            [str(KDE_DAEMON)],
            env=env, cwd=str(ROOT),
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=CREATE_NO_WINDOW
        )
        time.sleep(2.0)
        force_refresh = True

    if force_refresh:
        subprocess.run(
            [str(KDE_CLI), "--refresh"],
            env=env, cwd=str(ROOT),
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=CREATE_NO_WINDOW
        )
        time.sleep(0.4)
    return env


def fast_list_online_paired_devices(env: dict) -> tuple[bool, list[dict]]:
    """Fast path: query kdeconnect-cli directly without slow tasklist checks."""
    r = subprocess.run(
        [str(KDE_CLI), "--list-available"],
        env=env, cwd=str(ROOT),
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        creationflags=CREATE_NO_WINDOW
    )
    if r.returncode != 0:
        return False, []
    devices = []
    for line in r.stdout.splitlines():
        m = re.match(r"^\s*-\s+(.+?):\s+([A-Za-z0-9_\-]+)\s+\(.*paired.*reachable.*\)", line)
        if m:
            devices.append({"id": m.group(2).strip(), "name": m.group(1).strip()})
    return True, devices


def send_items(device_id: str, paths: list[str], env: dict):
    tmp_zips = []
    try:
        for raw in paths:
            p = pathlib.Path(raw)
            if not p.exists():
                continue
            target = p
            if p.is_dir():
                TMP_SEND_DIR.mkdir(parents=True, exist_ok=True)
                zip_path = TMP_SEND_DIR / f"{p.name}.zip"
                with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as zf:
                    for root_dir, _, files in os.walk(p):
                        for fn in files:
                            fp = pathlib.Path(root_dir) / fn
                            zf.write(fp, fp.relative_to(p.parent))
                target = zip_path
                tmp_zips.append(zip_path)
            subprocess.run(
                [str(KDE_CLI), "-d", device_id, "--share", str(target)],
                env=env, cwd=str(ROOT),
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                creationflags=CREATE_NO_WINDOW
            )
    finally:
        if tmp_zips:
            time.sleep(3.0)
            for zp in tmp_zips:
                try:
                    zp.unlink(missing_ok=True)
                except Exception:
                    pass


def show_picker(paths: list[str], force_rescan: bool = False):
    # Background Tailscale & Share-only check so popup appears immediately (0 ms block)
    threading.Thread(target=lambda: (sync_tailscale_custom_devices(), enforce_share_only_plugins()), daemon=True).start()

    env = _base_env()
    if force_rescan:
        env = ensure_daemon_running(force_refresh=True)
        _, devices = fast_list_online_paired_devices(env)
    else:
        ok, devices = fast_list_online_paired_devices(env)
        if not ok:
            env = ensure_daemon_running(force_refresh=True)
            _, devices = fast_list_online_paired_devices(env)

    payload = json.dumps({"count": len(paths), "devices": devices}, ensure_ascii=False)
    r = subprocess.run(
        [
            "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
            "-STA", "-File", str(PICKER_PS1), payload
        ],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        creationflags=CREATE_NO_WINDOW
    )
    picked = r.stdout.strip()
    if picked == "__RESCAN__":
        show_picker(paths, force_rescan=True)
    elif picked:
        send_items(picked, paths, env)


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "--start":
        sync_tailscale_custom_devices()
        enforce_share_only_plugins()
        ensure_daemon_running()
    elif len(sys.argv) >= 3 and sys.argv[1] == "--pick":
        show_picker(sys.argv[2:])
