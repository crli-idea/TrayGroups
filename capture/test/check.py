"""Use a disposable plugin package and a separately built PlugHelm session."""
import ctypes as c
from datetime import datetime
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
APP = "crli.capture"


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
    group = root / "plugins" / "Tools"
    home = group / "capture"
    package = home / "app"
    package.mkdir(parents=True)
    (group / "group.yml").write_text("name: Tools")
    manifest = Path(__file__).resolve().parents[1] / "plugin.yml"
    shutil.copy2(manifest, package)
    shutil.copy2(dll, package / "capture.dll")
    policy = dict(manifest=hashlib.sha256(manifest.read_bytes()).hexdigest(),
                  module=hashlib.sha256(dll.read_bytes()).hexdigest())
    (root / "config.yml").write_text(json.dumps({"enabled": {APP: policy}}))
    return home


class Manager:
    def __init__(self, root):
        self.seq = 0
        self.proc = subprocess.Popen([root / "plughelm.exe"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def call(self, op, action="", success=True):
        self.seq += 1
        data = (APP + "/" + action).encode() if action else b""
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
        assert set(rows[0]["actions"]) == {"now", "settings", "open", "pause", "resume", "reload"}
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
    while h := u.FindWindowExW(0, h, "#32770", "定时截图 · TrayGroups"):
        owner = c.c_ulong()
        u.GetWindowThreadProcessId(h, c.byref(owner))
        if owner.value == pid and (not visible or u.IsWindowVisible(h)):
            return h


def exercise(host, home):
    host.ready()
    cfg = home / "config.yml"
    assert not cfg.exists()
    if "--desktop" in sys.argv:
        from PIL import Image
        host.call(5, "now")
        first, = list((home / "resource").glob("*/*.png"))
        datetime.strptime(first.parent.name, "%Y-%m-%d")
        with Image.open(first) as image:
            image.verify()
        print("PASS default resource path without UI or config")
    h = host.settings()
    field = u.GetDlgItem(h, 12)
    def hidden():
        wait(lambda: not u.IsWindowVisible(h))
        assert u.IsWindow(h) and u.GetDlgItem(h, 12) == field and dialog(host.pid) == h
    def text(i):
        buf = c.create_unicode_buffer(1024)
        u.SendMessageW(u.GetDlgItem(h, i), 13, len(buf), buf)
        return buf.value
    def edit(i, value):
        assert u.SendMessageW(u.GetDlgItem(h, i), 12, 0, value)
    def click(i):
        button = u.GetDlgItem(h, i)
        assert button and u.IsWindowEnabled(button) and u.IsWindowVisible(button)
        u.SendMessageW(button, 0xf5, 0, 0)
    assert [text(i) for i in (11, 12, 13)] == ["10", "resource", "HH-mm"]
    assert text(20).startswith("下次") and text(21).endswith(".png")
    if "--preview" in sys.argv:
        from PIL import ImageGrab
        time.sleep(.3)
        ImageGrab.grab(window=h).save(Path(os.environ["CARGO_TARGET_DIR"]) / "test" / "capture-ui.png")
    edit(11, "0")
    click(1)
    wait(lambda: "1440" in text(22))
    assert not cfg.exists()
    edit(11, "1")
    edit(13, "HH:mm")
    click(1)
    wait(lambda: "格式无效" in text(22))
    edit(12, "测试截图")
    edit(13, "'sample'")
    click(10)
    click(1)
    wait(lambda: text(20) == "已暂停" and "已保存" in text(22))
    assert "测试截图" in cfg.read_text(encoding="utf8")
    edit(12, "discard")
    u.PostMessageW(h, 16, 0, 0)
    hidden()
    host.call(5, "reload")
    assert host.settings() == h
    assert text(12) == "测试截图" and text(20) == "已暂停"
    saved = cfg.read_bytes()
    cfg.write_text("interval_minutes: 0")
    host.call(5, "reload", False)
    assert text(20) == "已暂停" and "1440" in text(22)
    click(1)
    wait(lambda: "文件已被修改" in text(22))
    assert cfg.read_text() == "interval_minutes: 0"
    cfg.write_bytes(saved)
    host.call(5, "reload")
    print("PASS settings, validation, stale edits, reopen, reload, cancel")
    folder = home / "测试截图"
    if "--folder" in sys.argv:
        click(15)
        wait(folder.is_dir)
        subprocess.run(["powershell", "-NoProfile", "-Command", """
            $shell = New-Object -ComObject Shell.Application
            for ($n=0; $n -lt 40; $n++) {
                foreach ($window in $shell.Windows()) {
                    if ($window.Document.Folder.Self.Path -eq $env:CAPTURE_FIXTURE) { $window.Quit(); exit 0 }
                }
                Start-Sleep -Milliseconds 150
            }
            exit 1
        """], env=dict(os.environ, CAPTURE_FIXTURE=str(folder)), timeout=10, check=True)
        print("PASS open folder")
    if "--desktop" in sys.argv or "--locked" in sys.argv:
        locked = "--locked" in sys.argv
        host.call(5, "now", not locked)
        click(14)
        if locked:
            wait(lambda: "跳过" in text(22))
            assert not list(home.rglob("*.png"))
            print("PASS locked desktop skipped")
        else:
            from PIL import Image
            first, second = wait(lambda: sorted(folder.rglob("*.png")) if len(list(folder.rglob("*.png"))) == 2 else None)
            assert first.name == "sample.png" and second.name == "sample_2.png"
            for file in (first, second):
                datetime.strptime(file.parent.name, "%Y-%m-%d")
                with Image.open(file) as pic:
                    pic.load()
                    assert pic.size == (u.GetSystemMetrics(78), u.GetSystemMetrics(79)) and pic.getbbox()
                    print("PASS PNG", pic.size)
        assert not list(home.rglob("*.tmp"))
    click(2)
    hidden()
    host.call(5, "resume")
    assert text(20) == "已暂停"
    if "--clock" in sys.argv:
        start = datetime.now()
        wait(lambda: datetime.now().minute != start.minute, 65)
        if "--locked" in sys.argv:
            time.sleep(.5)
            assert not list(home.rglob("*.png"))
        else:
            wait(lambda: len(list(folder.rglob("*.png"))) == 3)
        assert text(20) == "已暂停" and not u.IsWindowVisible(h)
        assert host.settings() == h
        assert text(20).startswith("下次")
        assert ("跳过" if "--locked" in sys.argv else "sample_3.png") in text(22), text(22)
        click(2)
        hidden()
        print("PASS scheduled operation while settings were hidden")
    host.call(5, "pause")
    for _ in range(3):
        assert host.settings() == h
        assert text(20) == "已暂停" and text(12) == "测试截图"
        edit(12, "unsaved")
        assert host.settings() == h and text(12) == "unsaved"
        host.call(5, "resume", False)
        u.SendMessageW(h, 16, 0, 0)
        hidden()
    print("PASS same window reused, discarded drafts, pending changes preserved on activation")
    assert int(host.call(2)) == host.pid


if __name__ == "__main__":
    work = Path(os.environ["CARGO_TARGET_DIR"]) / "test" if "CARGO_TARGET_DIR" in os.environ else None
    if work:
        work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        root = Path(tmp).resolve()
        home = stage(root, Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
        host = Manager(root)
        try:
            exercise(host, home)
        finally:
            host.close()
        assert not u.IsWindow(host.h)
        host = Manager(root)
        try:
            host.ready()
            host.call(5, "reload")
            assert not dialog(host.pid)
            h = host.settings()
            assert u.SendMessageW(u.GetDlgItem(h, 10), 0xf0, 0, 0) == 0
        finally:
            host.close()
        assert not u.IsWindow(h)
        print("PASS pause persisted after restart, shutdown with window open")
