"""Use a disposable plugin package and a separately built PlugHelm session."""
import ctypes as c
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time

u = c.windll.user32
u.SetThreadDpiAwarenessContext(c.c_void_p(-4))
APP = "crli.sshfs"


def wait(fn, timeout=6):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if result := fn():
            return result
        time.sleep(.05)
    raise AssertionError(fn)


def stage(root, core, dll):
    for name in ("plughelm.exe", "plughelm-runtime.exe"):
        shutil.copy2(core / name, root)
    group = root / "plugins" / "TrayGroups" / "Network"
    home = group / "sshfs"
    package = home / "app"
    package.mkdir(parents=True)
    (group.parent / "group.yml").write_text("name: TrayGroups")
    (group / "group.yml").write_text("name: Network")
    manifest = Path(__file__).resolve().parents[1] / "plugin.yml"
    shutil.copy2(manifest, package)
    shutil.copy2(dll, package / "sshfs.dll")
    shutil.copy2(dll.with_name("sshfs-io.exe"), package)
    policy = dict(manifest=hashlib.sha256(manifest.read_bytes()).hexdigest(),
                  module=hashlib.sha256(dll.read_bytes()).hexdigest())
    (root / "config.yml").write_text(json.dumps({"enabled": {APP: policy}}))
    return home


class Manager:
    def __init__(self, root):
        self.seq = 0
        self.proc = subprocess.Popen([root / "plughelm.exe"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def call(self, op, action="", success=True, target=APP):
        self.seq += 1
        data = (target + "/" + action).encode() if action else b""
        self.proc.stdin.write(struct.pack(">2sBBII", b"PH", 1, op, self.seq, len(data)) + data)
        self.proc.stdin.flush()
        header = self.proc.stdout.read(12)
        _, _, status, seq, size = struct.unpack(">2sBBII", header)
        reply = self.proc.stdout.read(size)
        assert seq == self.seq and status == (128 if success else 255), (action, status, reply)
        return reply

    def ready(self):
        rows = json.loads(self.call(1))
        assert len(rows) == 1 and rows[0]["status"] == "ready", rows
        assert set(rows[0]["actions"]) == {"settings", "check"}
        self.pid = int(self.call(2))
        assert not dialog(self.pid), "unexpected settings window at startup"

    def settings(self):
        self.call(5, "settings")
        self.h = wait(lambda: dialog(self.pid, visible=True))
        return self.h

    def close(self):
        self.call(4)
        assert self.proc.wait(6) == 0


def dialog(pid, visible=False):
    h = 0
    while h := u.FindWindowExW(0, h, "#32770", "SSHFS 网络盘 · TrayGroups"):
        owner = c.c_ulong()
        u.GetWindowThreadProcessId(h, c.byref(owner))
        if owner.value == pid and (not visible or u.IsWindowVisible(h)):
            return h


def field(hwnd, i):
    buf = c.create_unicode_buffer(1024)
    u.SendMessageW(u.GetDlgItem(hwnd, i), 13, len(buf), buf)
    return buf.value


def exercise(host, home):
    host.ready()
    host.call(5, "check")
    host.call(5, "repair", False)
    assert not dialog(host.pid)
    cfg = home / "config.yml"
    assert not cfg.exists()
    print("PASS headless check and unauthorized command")
    h = host.settings()

    def text(i):
        return field(h, i)

    def edit(i, value):
        assert u.SendMessageW(u.GetDlgItem(h, i), 12, 0, value)

    def click(i):
        button = u.GetDlgItem(h, i)
        assert button and u.IsWindowEnabled(button) and u.IsWindowVisible(button)
        u.SendMessageW(button, 0xf5, 0, 0)

    def rows():
        box = u.GetDlgItem(h, 20)
        for i in range(u.SendMessageW(box, 0x18b, 0, 0)):
            buf = c.create_unicode_buffer(1024)
            u.SendMessageW(box, 0x189, i, buf)
            yield buf.value

    assert not u.SendMessageW(u.GetDlgItem(h, 10), 0xf0, 0, 0)
    assert (text(11), text(12)) == ("60", "3")
    wait(lambda: not any("正在检测" in s for s in rows()))
    states = [s.split("    ")[1] for s in rows()]
    print("Read-only drive states:", states)
    assert "检测组件不可用" not in states
    if not states or set(states) == {"正常"}:
        click(15)
        wait(lambda: "尚未达到" in text(22) or "请先选择" in text(22))
    click(14)
    wait(lambda: "重新检测" in text(22))
    edit(11, "0")
    click(1)
    wait(lambda: "3600" in text(22))
    assert not cfg.exists()
    edit(11, "5")
    edit(12, "4")
    assert host.settings() == h and text(12) == "4"
    click(1)
    wait(lambda: "已保存" in text(22))
    assert all(line in cfg.read_text() for line in
               ["auto_repair: false", "interval_seconds: 5", "failure_threshold: 4"])
    edit(11, "7")
    click(2)
    wait(lambda: not u.IsWindowVisible(h))
    assert host.settings() == h and text(11) == "5"
    u.PostMessageW(h, 16, 0, 0)
    wait(lambda: not u.IsWindowVisible(h))
    logfile = home / "logs/sshfs.log"
    if "正常" in states:
        wait(logfile.exists)
        # A read might already be pending at close. Require another full cycle.
        def confirmed():
            lines = logfile.read_text(encoding="utf8").splitlines()
            assert not any("@" in line or "重连" in line for line in lines)
            return [(int(parts[0]), parts[1]) for line in lines if
                    len(parts := line.split()) == 5 and parts[2:4] == ["正常", "win32=0"]]
        start = len(confirmed())
        def repeated():
            events = confirmed()[start:]
            return any(new >= old + 4 and a == b for old, a in events for new, b in events)
        wait(repeated, 14)
        assert not u.IsWindowVisible(h)
        print("PASS two successful reads after close on the same drive, log contains no remote")
    print("PASS settings, validation, save, cancel, X and reopen")


def combined(root, manifest, binary):
    """Use a separate public package, not another App's working tree."""
    import yaml
    spec = yaml.safe_load(manifest.read_bytes())
    action = spec["provides"]["management.open.v1"]
    app = root/"plugins"/"view"/"app"
    app.mkdir(parents=True)
    shutil.copy2(binary, app/spec["entry"])
    shutil.copy2(manifest, app/"plugin.yml")
    policy = json.loads((root/"config.yml").read_bytes())
    policy["enabled"][spec["id"]] = dict(
        manifest=hashlib.sha256(manifest.read_bytes()).hexdigest(),
        module=hashlib.sha256(binary.read_bytes()).hexdigest(),
        access=["list","probe","call"],calls=[APP+"/settings"])
    (root/"config.yml").write_text(json.dumps(policy))
    host = Manager(root)
    try:
        apps = json.loads(host.call(1))
        assert len(apps) == 2 and all(a["status"] == "ready" for a in apps)
        host.pid = int(host.call(2))
        host.call(5, action, target=spec["id"])
        def window():
            hwnd = 0
            while hwnd := u.FindWindowExW(0, hwnd, "#32770", "PlugHelm"):
                owner = c.c_ulong()
                u.GetWindowThreadProcessId(hwnd, c.byref(owner))
                if owner.value == host.pid and u.IsWindowVisible(hwnd):
                    return hwnd
        h = wait(window)
        wait(lambda: "共 2 个应用" in field(h, 15))
        tree = u.GetDlgItem(h, 10)
        assert u.SendMessageW(tree, 0x1105, 0, 0) == 4
        x = 3 * u.SendMessageW(tree, 0x1106, 0, 0) + 6
        index = next(i for i,a in enumerate(apps) if a["id"] == APP) + 2
        y = (2*index+1) * u.SendMessageW(tree, 0x111c, 0, 0) // 2
        for msg in (513, 514, 515, 514):
            u.PostMessageW(tree, msg, int(msg != 514), (y << 16) | x)
        wait(lambda: "已完成" in field(h, 15))
        settings = wait(lambda: dialog(host.pid, visible=True))
        saved = field(settings, 11), field(settings, 12)
        assert saved == ("5", "4"), saved
        assert not u.SendMessageW(u.GetDlgItem(settings,10), 0xf0, 0, 0)
        u.PostMessageW(settings, 16, 0, 0)
        wait(lambda: not dialog(host.pid, visible=True))
        print("PASS shared view → TrayGroups → Network → SSHFS settings, persisted values")
    finally:
        host.close()
        time.sleep(.5)
    assert not dialog(host.pid)


if __name__ == "__main__":
    core, dll = map(lambda p: Path(p).resolve(), sys.argv[1:3])
    base = dll.parents[1] / "test"
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base) as temp:
        root = Path(temp)
        home = stage(root, core, dll)
        host = Manager(root)
        try:
            exercise(host, home)
        finally:
            host.close()
        assert not dialog(host.pid)
        print("PASS Runtime shutdown")
        time.sleep(.5)
        if len(sys.argv) > 3:
            combined(root, Path(sys.argv[3]).resolve(), Path(sys.argv[4]).resolve())
