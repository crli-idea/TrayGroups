"""Windows x64: use three disposable icons. Never apply rules to personal apps."""
import ctypes as c
import json
import os
from pathlib import Path
import queue
import shutil
import subprocess as sp
import sys
import hashlib
import tempfile
import threading
import time

if not __debug__:
    raise RuntimeError("Run without -O: this test requires assertions")

user = c.windll.user32
user.FindWindowW.restype = c.c_void_p
user.FindWindowW.argtypes = [c.c_wchar_p, c.c_wchar_p]
user.PostMessageW.argtypes = [c.c_void_p, c.c_uint, c.c_size_t, c.c_ssize_t]
user.SendMessageW.argtypes = user.PostMessageW.argtypes
user.SendMessageW.restype = c.c_ssize_t
user.SendNotifyMessageW.argtypes = user.PostMessageW.argtypes
user.SendMessageTimeoutW.argtypes = user.PostMessageW.argtypes + [c.c_uint, c.c_uint, c.POINTER(c.c_size_t)]
user.SendMessageTimeoutW.restype = c.c_ssize_t
user.GetDlgItem.argtypes = [c.c_void_p, c.c_int]
user.GetDlgItem.restype = c.c_void_p
here = Path(__file__).resolve().parent
build = here.parents[1] / "target" / "test"
build.mkdir(exist_ok=True)
sys.dont_write_bytecode = True


def lines(stream):
    q = queue.Queue()

    def read():
        for line in stream:
            q.put(line)

    threading.Thread(target=read, daemon=True).start()
    return q


def post(hwnd, message, w=0, l=0):
    assert user.PostMessageW(hwnd, message, w, l)


def launch():
    global host, replies
    host = sp.Popen([manager, "--root", root, "serve"], stdin=sp.PIPE, stdout=sp.PIPE)
    replies = lines(host.stdout)


def request(op, error=None, **params):
    global seq
    seq += 1
    msg = dict(id=seq, op=op, plugin="tray", **params)
    host.stdin.write(json.dumps(msg).encode() + b"\n")
    host.stdin.flush()
    reply = json.loads(replies.get(timeout=10))
    assert reply["id"] == seq and reply.get("error") == error, (op, reply.get("error"), error)
    return reply.get("result")


def call(name, **params):
    return request("call", command="tray." + name, params=params)


def sample():
    icons = call("list")["icons"]
    return {i["id"]: i for i in icons if i["path"] == str(fixture).lower()}


def check_hidden(fold):
    rows = sample()
    for n in (71, 72):
        assert rows[n]["hidden"] == fold and rows[n]["owned"] == fold, rows[n]
    assert rows[73]["hidden"] and not rows[73]["owned"]


def window():
    h = user.FindWindowW("RustBase.Tray.Panel", None)
    pid = c.c_uint()
    user.GetWindowThreadProcessId(c.c_void_p(h), c.byref(pid))
    assert h and pid.value == tray_pid
    return h


def menu_windows():
    result = []

    @c.WINFUNCTYPE(c.c_int, c.c_void_p, c.c_ssize_t)
    def collect(h, _):
        h = c.c_void_p(h)
        pid = c.c_uint()
        user.GetWindowThreadProcessId(h, c.byref(pid))
        if pid.value == tray_pid and user.IsWindowVisible(h):
            name = c.create_unicode_buffer(120)
            user.GetClassNameW(h, name, 120)
            if name.value == "#32768":
                result.append(h.value)
        return 1

    user.EnumWindows(collect, 0)
    return result


def wait_for(condition, description):
    deadline = time.monotonic() + 2
    while not condition():
        if time.monotonic() >= deadline:
            raise AssertionError(description)
        time.sleep(0.025)


def tray_delivery():
    # Sent callbacks go straight to WndProc, even while GetMessage is waiting.
    # A test using PostMessage alone cannot detect a broken WndProc.
    h = window()
    def visible():
        return user.IsWindowVisible(c.c_void_p(h))

    for method in ("SendMessageTimeoutW", "SendNotifyMessageW", "PostMessageW"):
        def notify(event, icon=1):
            args = (h, 0x8001, 0, (icon << 16) | event)
            if method == "SendMessageTimeoutW":
                args += (2, 1000, c.byref(c.c_size_t()))
            assert getattr(user, method)(*args), method

        notify(1024, icon=2)
        notify(0x202)  # v4 release must not cause a second activation.
        notify(1024)
        wait_for(visible, method + ": left click did not open the panel")
        notify(1025)
        wait_for(lambda: not visible(), method + ": keyboard activation did not toggle the panel")
        notify(123)
        wait_for(menu_windows, method + ": right click did not open the menu")
        post(h, 256, 27)
        wait_for(lambda: not menu_windows(), method + ": menu did not close")
        print("PASS T notification delivery", method, flush=True)

    if "--explorer" in sys.argv[2:]:
        from explorer import click_toolbar
        for right, opened in ((False, visible), (True, menu_windows)):
            click_toolbar(h, right, opened, wait_for)
            time.sleep(0.2)
            assert opened(), "T immediately closed after Explorer activation"
            post(h, 256, 27)
            wait_for(lambda: not opened(), "T did not dismiss after Escape")
            print("PASS Explorer toolbar", "right menu" if right else "left panel", flush=True)


def assign_in_menu():
    h = window()
    assert user.SendNotifyMessageW(h, 0x8001, 0, (1 << 16) | 123)
    wait_for(menu_windows, "T context menu missing")
    top = menu_windows()[0]
    user.SendMessageW(top, 0x1e5, 0, 0)  # MN_SELECTITEM
    post(h, 256, 39)  # Right
    time.sleep(0.25)
    sub = next(x for x in menu_windows() if x != top)
    menu = c.c_void_p(user.SendMessageW(sub, 0x1e1, 0, 0))
    for i in range(user.GetMenuItemCount(menu)):
        label = c.create_unicode_buffer(180)
        user.GetMenuStringW(menu, i, label, 179, 1024)
        if label.value == "Tray fixture 0 · 71":
            user.SendMessageW(sub, 0x1e5, i, 0)
            assert user.GetMenuState(menu, i, 1024) & 128
            break
    else:
        raise AssertionError("no exact fixture in the submenu")
    post(h, 256, 13)
    time.sleep(0.25)
    edit = user.GetDlgItem(h, 10)
    assert edit
    name = c.create_unicode_buffer("编辑测试")
    assert user.SendMessageW(edit, 12, 0, c.addressof(name))
    post(edit, 256, 13)
    time.sleep(0.35)
    rows = sample()
    assert rows[71]["owned"] and rows[71]["hidden"] and not rows[72]["owned"] and not rows[73]["owned"]
    print("PASS right T menu and Chinese group name")


def click(index, msg, expected):
    rows = sample()
    names = [rows[n]["group"] for n in (71, 72)]
    assert len(set(names)) == 2
    position = sorted(names).index(names[index])
    h = window()
    post(h, 0x8001, 0, (1 << 16) | 1024)
    for _ in range(60):
        if user.IsWindowVisible(c.c_void_p(h)):
            break
        time.sleep(0.03)
    assert user.IsWindowVisible(c.c_void_p(h)), "T did not open"
    dpi = user.GetDpiForWindow(c.c_void_p(h))
    xy = 52 * dpi // 96 | (((62 + 100 * position) * dpi // 96) << 16)
    if msg == 0x203:
        post(h, 0x202, 0, xy)
    post(h, msg, 0, xy)
    actual = []
    until = time.monotonic() + 3
    while time.monotonic() < until and len(actual) < len(expected):
        source, event, icon = map(int, callbacks.get(timeout=3).split())
        if event in {513, 514, 515, 516, 517, 123, 1024}:
            assert source == index and icon == 71 + index, (position, index, source, icon)
            actual.append(event)
    assert actual == expected, (actual, expected)
    print("PASS callback", index, actual, flush=True)


def current_pid():
    h = user.FindWindowW("RustBase.Tray.Panel", None)
    pid = c.c_uint()
    user.GetWindowThreadProcessId(c.c_void_p(h), c.byref(pid))
    return pid.value


def crash_isolated_plugin(path):
    # Only terminate the test package, never a different T in this session.
    kernel = c.windll.kernel32
    kernel.OpenProcess.restype = c.c_void_p
    handle = c.c_void_p(kernel.OpenProcess(0x101001, False, tray_pid))
    assert handle
    try:
        image = c.create_unicode_buffer(32768)
        size = c.c_uint(len(image))
        assert kernel.QueryFullProcessImageNameW(handle, 0, image, c.byref(size))
        assert os.path.samefile(image.value, path)
        assert kernel.TerminateProcess(handle, 1)
        assert kernel.WaitForSingleObject(handle, 3000) == 0
    finally:
        kernel.CloseHandle(handle)


def run():
    global tray_pid
    assert not current_pid(), "another tray instance is running"
    assert request("list") == []
    package = root / "plugins" / "tray"
    package.mkdir(parents=True)
    shutil.copy2(exe, package)
    shutil.copy2(here.parents[1] / "plugins" / "tray" / "plugin.yml", package)
    assert not request("refresh")[0]["enabled"]
    request("start", error="disabled")
    assert not current_pid()
    request("enable", revision=0)
    initial = request("start")
    assert initial["ready"] and initial == request("start")
    tray_pid = current_pid()
    assert tray_pid and tray_pid != host.pid
    print("PASS manager discovery, disabled, enabled, ready and single instance")
    rows = sample()
    assert set(rows) == {71, 72, 73} and rows[72]["guid"] and not rows[71]["guid"]
    check_hidden(False)
    request("commit", patch={"interval_seconds": 0}, revision=1, error="plugin:interval_seconds")
    assert request("status")["revision"] == 1
    tray_delivery()
    assign_in_menu()
    assert sample()[71]["group"] == "编辑测试"
    call("assign", key=rows[72]["key"], group="第二组")
    check_hidden(True)
    assert journal.exists() and groups.is_file()
    assert request("commit", patch={"fold": False}, revision=1)["applied"] == 2
    check_hidden(False)
    assert request("commit", patch={"fold": True}, revision=2)["applied"] == 3
    check_hidden(True)
    assert current_pid() == tray_pid
    print("PASS persistent groups and live settings reload")
    click(0, 0x202, [513, 514])
    click(1, 0x203, [513, 1024, 515])
    click(1, 0x205, [516, 517, 123])
    time.sleep(1.7)
    check_hidden(True)
    call("restore")
    check_hidden(False)
    call("resume")
    check_hidden(True)
    saved = groups.read_bytes()
    assert request("stop")["stopped"]
    assert not current_pid() and not journal.exists()
    assert request("start")["instance"] != initial["instance"]
    tray_pid = current_pid()
    check_hidden(True)
    print("PASS managed stop and start, original pre-hidden icon untouched")
    crash_isolated_plugin(package / exe.name)
    assert journal.is_file() and request("status")["state"] == "stopped"
    # Start without the rules: only the previous restore journal identifies
    # the two hidden icons that must return to Windows.
    groups.rename(groups.with_suffix(".saved"))
    assert request("start")["ready"]
    tray_pid = current_pid()
    check_hidden(False)
    assert not journal.exists()
    groups.write_bytes(saved)
    call("refresh")
    check_hidden(True)
    print("PASS plugin crash, journal recovery without rules, manual refresh")
    host.kill()
    host.wait(5)
    wait_for(lambda: not current_pid() and not journal.exists(), "host disconnect failed to restore")
    launch()
    assert request("start")["ready"]
    tray_pid = current_pid()
    check_hidden(True)
    assert groups.read_bytes() == saved
    request("disable", revision=3)
    assert not current_pid() and not journal.exists()
    print("PASS abrupt manager loss, next session and disable")


seq = 0
manager, exe = (Path(p).resolve() for p in sys.argv[1:3])
digest = hashlib.sha256(manager.read_bytes()).digest()
user.SetProcessDpiAwarenessContext(c.c_void_p(-4))
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root = Path(tmp)
    journal = root / "data" / "tray" / "restore.json"
    groups = journal.with_name("groups.yml")
    fixture = root / "tray-sample.exe"
    sp.run([os.getenv("CC", "gcc"), here / "icons.c", "-o", fixture,
            "-lole32", "-lshell32", "-luser32"], check=True)
    receiver = sp.Popen([fixture], stdout=sp.PIPE)
    callbacks = lines(receiver.stdout)
    target = int(callbacks.get(timeout=6).split()[1])
    launch()
    try:
        run()
    finally:
        try:
            if host.poll() is None:
                request("exit")
                assert host.wait(8) == 0
        finally:
            if receiver.poll() is None:
                post(target, 16)
                receiver.wait(5)
    assert digest == hashlib.sha256(manager.read_bytes()).digest()
