"""Use a disposable plugin package and a separately built PlugHelm session."""
import ctypes as c
import yaml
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
APP = "crli.wallpaper"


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
    home = group / "wallpaper"
    package = home / "app"
    package.mkdir(parents=True)
    (group / "group.yml").write_text("name: Tools")
    manifest = Path(__file__).resolve().parents[1] / "plugin.yml"
    shutil.copy2(manifest, package)
    shutil.copytree(manifest.parent / "resources",package / "resources")
    shutil.copy2(dll, package / "wallpaper.dll")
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
        assert set(rows[0]["actions"]) == {"settings","identify","apply"}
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
    while h := u.FindWindowExW(0, h, "#32770", "显示器设置 · TrayGroups"):
        owner = c.c_ulong()
        u.GetWindowThreadProcessId(h, c.byref(owner))
        if owner.value == pid and (not visible or u.IsWindowVisible(h)):
            return h

def exercise(host,home):
    cfg=home/"config.yml"
    cfg.write_text("# keep\ndefaults:\n  wallpaper_mode: keep # layout\n  apply_on_startup: false\n",encoding="utf8")
    host.ready()
    host.call(5,"apply",False)
    def label():
        x=0
        while x:=u.FindWindowExW(0,x,"Static","1"):
            proc=c.c_ulong()
            u.GetWindowThreadProcessId(x,c.byref(proc))
            if proc.value==host.pid and u.IsWindowVisible(x): return x
    host.call(5,"identify")
    mark=wait(label)
    wait(lambda:not u.IsWindow(mark))
    assert not dialog(host.pid)
    print("PASS headless no match and temporary screen labels")
    h=host.settings()
    def child(i):return u.GetDlgItem(h,i)
    def text(i):
        buf=c.create_unicode_buffer(1024)
        u.SendMessageW(child(i),13,1024,buf)
        return buf.value
    def click(i):
        assert u.IsWindowVisible(child(i)) and u.IsWindowEnabled(child(i))
        u.SendMessageW(child(i),0xf5,0,0)
    def choose(i,n):
        assert u.SendMessageW(child(i),0x14e,n,0)==n
        u.SendMessageW(h,273,i|(1<<16),child(i))
        # The worker may still be generating the previous thumbnail. Wait for the
        # posted selection action, rather than assuming a particular decode time.
        if i==10 and n==0:
            wait(lambda:"离线" not in text(24))
        elif i==10 and n>=u.GetSystemMetrics(80):
            wait(lambda:"离线" in text(24))
    def picker():
        other=u.GetLastActivePopup(h)
        return other if other!=h and u.GetWindow(other,4)==h and u.IsWindowVisible(other) else 0
    def thumb():return u.SendMessageW(child(20),0x173,0,0)
    assert "未指定" in text(21)
    if "当前 0°" in text(24) and u.GetSystemMetrics(80)==1:
        # Exercise both success paths with the existing orientation and no image changes.
        choose(19,1)
        click(1)
        wait(lambda:"已保存并应用" in text(23))
        host.call(5,"apply")
        assert "当前 0°" in text(24)
        print("PASS apply and reapply unchanged orientation")
        choose(19,0)
    click(1)
    wait(lambda:"没有匹配" in text(23))
    click(11)
    mark=wait(label)
    wait(lambda:not u.IsWindow(mark))
    click(15)
    wait(lambda:"此屏专用" in text(21) or "没有可用" in text(23))
    click(14)
    wait(lambda:"未指定" in text(21))
    click(13)
    popup=wait(picker)
    host.call(5,"apply",False)
    box=wait(lambda:u.GetDlgItem(popup,1148))
    file=home/"outside.jpg"
    shutil.copyfile(home/"app/resources/wallpaper_4717x2984.jpg",file)
    original=file.read_bytes()
    pictures=home/"resources"
    pictures.mkdir()
    collision=pictures/"wallpaper_4717x2984.jpg"
    collision.write_bytes(b"existing file")

    assert u.SendMessageW(box,12,0,str(file))
    u.PostMessageW(popup,273,1,u.GetDlgItem(popup,1))
    wait(lambda:"此屏专用" in text(21) and thumb())
    assert text(22)==str(file) and list(pictures.iterdir())==[collision]
    assert u.SendMessageW(child(25),12,0,"办公屏")
    click(26)
    choose(17,4)
    click(18)
    wait(lambda:"已保存" in text(23))
    assert cfg.read_text(encoding="utf8").startswith("# keep")
    saved=yaml.safe_load(cfg.read_bytes())
    assert saved["defaults"]==dict(wallpaper_mode="fit",apply_on_startup=True)
    assert "# layout" in cfg.read_text(encoding="utf8")
    profile=next(iter(saved["monitors"].values()))
    assert profile["name"]=="办公屏"
    assert profile["wallpaper"]=="resources/wallpaper_4717x2984_2.jpg",profile["wallpaper"]
    assert collision.read_bytes()==b"existing file" and file.read_bytes()==original
    assert (home/profile["wallpaper"]).read_bytes()==original
    click(13)
    popup=wait(picker)
    box=wait(lambda:u.GetDlgItem(popup,1148))
    assert u.SendMessageW(box,12,0,str(file))
    u.PostMessageW(popup,273,1,u.GetDlgItem(popup,1))
    wait(lambda:text(22)==str(file))
    click(18)
    wait(lambda:"已保存" in text(23))
    assert len(list(pictures.iterdir()))==2
    file.unlink()
    print("PASS picker, relative copy, original intact, collision, duplicate, defaults, name")
    click(14)
    wait(lambda:"未指定" in text(21))
    assert host.settings()==h and "未指定" in text(21)
    u.PostMessageW(h,16,0,0)
    wait(lambda:not u.IsWindowVisible(h) and not thumb())
    assert host.settings()==h and "此屏专用" in text(21)
    wait(thumb)
    assert text(22)==profile["wallpaper"] and text(25)=="办公屏"
    assert u.SendMessageW(child(26),0xf0,0,0)==1
    with cfg.open("a",encoding="utf8") as f:f.write("future: keep\n")
    click(18)
    wait(lambda:"配置已变化" in text(23))
    click(12)
    wait(lambda:"切换显示器" in text(23))
    count=u.SendMessageW(child(10),0x146,0,0)
    for i in range(count):
        choose(10,i)
        if "离线" in text(24):
            choose(19,2)
            click(18)
            wait(lambda:"已保存" in text(23))
            saved=yaml.safe_load(cfg.read_bytes())
            assert any(p.get("rotation")==90 for p in saved["monitors"].values()) and saved["future"]=="keep"
            assert profile in saved["monitors"].values()
            click(12)
            wait(lambda:u.SendMessageW(child(10),0x147,0,0)==0)
            choose(10,i)
            wait(lambda:"离线" in text(24) and u.SendMessageW(child(19),0x147,0,0)==2)
            print("PASS offline screen rotation saved and reopened")
            break
    choose(10,0)
    choose(17,0)
    click(2)
    wait(lambda:not u.IsWindowVisible(h))
    assert host.settings()==h and u.SendMessageW(child(17),0x147,0,0)==4
    print("PASS activation, close, thumbnail release, stale config, reload, layout discard",count,"screens")
    cfg.write_text("monitors: {test: {rotation: 45}}\n")
    host.call(5,"apply",False)
    click(12)
    wait(lambda:"rotation" in text(23))
    assert "45" in cfg.read_text()
    print("PASS invalid rotation rejected")
    click(13)
    wait(picker)
    return h

if __name__=="__main__":
    base=Path(os.environ["CARGO_TARGET_DIR"])/"test" if "CARGO_TARGET_DIR" in os.environ else None
    if base:base.mkdir(parents=True,exist_ok=True)
    tmp=tempfile.TemporaryDirectory(dir=base)
    try:
        root=Path(tmp.name).resolve()
        home=stage(root,Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve())
        host=Manager(root)
        try:
            h=exercise(host,home)
        finally:
            host.close()
        assert not u.IsWindow(h)
        print("PASS shutdown while native file picker open")
    finally:
        # Explorer can still hold a thumbnail briefly after the common file dialog exits.
        for attempt in range(21):
            try:
                tmp.cleanup()
                break
            except PermissionError:
                if attempt==20: raise
                time.sleep(.15)
