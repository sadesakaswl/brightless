#!/usr/bin/env python3
"""Launch a build or installed binary, check QML loading and second-instance activation.

On Windows run this only in a disposable CI account: QStandardPaths uses that user's
AppData. For Flatpak pass --flatpak with a disposable HOME.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

binary = str(Path(sys.argv[1]).resolve())
flatpak = sys.argv[2:] == ["--flatpak"]
with tempfile.TemporaryDirectory() as config, tempfile.TemporaryFile(mode="w+", encoding="utf-8", errors="replace") as log:
    macos = sys.platform == "darwin"
    platform = "cocoa" if macos else "windows" if os.name == "nt" else "offscreen"
    env = {**os.environ, "XDG_CONFIG_HOME": config, "QT_QPA_PLATFORM": platform,
           "QT_QUICK_BACKEND": "software", "QT_FORCE_STDERR_LOGGING": "1"}
    if macos:
        env.update(HOME=config, CFFIXED_USER_HOME=config)
    if flatpak:
        config_root = Path.home() / ".var/app/com.brightless.Brightless/config"
    elif macos:
        config_root = Path(config, "Library", "Preferences")
    else:
        config_root = Path(config)
    if os.name != "nt":
        settings = config_root / "brightless" / "settings.json"
        settings.parent.mkdir(parents=True)
        settings.write_text(json.dumps({"timings": [
            {"time": "12:30", "monitor_id": "disconnected-monitor", "control": control,
             "value": value, "enabled": False}
            for control, value in ((0x10, 50), (0x12, 50), (0x62, 50), (0xd6, 4), (0x60, 17))
        ]}), encoding="utf-8")
    first = subprocess.Popen([binary, "--autostart"], env=env, stdout=log, stderr=log)
    try:
        time.sleep(2)
        if first.poll() is not None:
            raise RuntimeError(f"Primary exited: {first.returncode}")
        if os.name != "nt":
            lock = config_root / "brightless" / "instance.lock"
            # Flatpak uses a separate PID namespace for the app.
            if not lock.is_file() or (not flatpak and lock.read_text().splitlines()[0] != str(first.pid)):
                raise RuntimeError("Primary did not lock the isolated configuration directory")
        for args in (["--autostart"], []):
            subprocess.run([binary, *args], env=env, stdout=log, stderr=log, check=True, timeout=15)
        if first.poll() is not None:
            raise RuntimeError("Primary exited after activation")
    except Exception:
        log.seek(0)
        print(log.read(), file=sys.stderr)
        raise
    finally:
        first.terminate()
        try:
            first.wait(timeout=5)
        except subprocess.TimeoutExpired:
            first.kill()
            first.wait()
        log.seek(0)
        output = log.read()
        if any(error in output for error in ("failed to load component", "ReferenceError:",
                                              "TypeError:", "is not a type", "Cannot assign")):
            raise RuntimeError(output)
print("Application startup, QML loading and activation passed")
