"""Opt-in desktop test. Send mouse messages to Explorer, never to the T callback."""
import ctypes as c
from ctypes import wintypes as w
import time

user = c.windll.user32
user.FindWindowExW.argtypes = [w.HWND, w.HWND, w.LPCWSTR, w.LPCWSTR]
user.FindWindowExW.restype = w.HWND
user.WindowFromPoint.argtypes = [w.POINT]
user.WindowFromPoint.restype = w.HWND
user.IsWindowVisible.argtypes = [w.HWND]


class IconAddress(c.Structure):
    _fields_ = [("size", w.DWORD), ("window", w.HWND), ("id", w.UINT), ("guid", c.c_byte * 16)]


def owner(hwnd):
    pid = w.DWORD()
    user.GetWindowThreadProcessId(w.HWND(hwnd), c.byref(pid))
    return pid.value


def send(hwnd, message, flags=0, coords=0):
    result = c.c_size_t()
    assert user.SendMessageTimeoutW(hwnd, message, flags, coords, 2, 1000, c.byref(result)), message


def location(hwnd):
    address = IconAddress(c.sizeof(IconAddress), hwnd, 1)
    r = w.RECT()
    status = c.windll.shell32.Shell_NotifyIconGetRect(c.byref(address), c.byref(r))
    assert status in (0, 1), "T is not registered"
    return status, (r.left + r.right) // 2, (r.top + r.bottom) // 2


def cursor():
    p = w.POINT()
    assert user.GetCursorPos(c.byref(p))
    return p.x, p.y


def click_toolbar(hwnd, right, visible, wait_for):
    bar = user.FindWindowW("Shell_TrayWnd", None)
    popup = user.FindWindowW("NotifyIconOverflowWindow", None)
    assert bar and not user.IsWindowVisible(popup), "close the overflow first"
    opened = False
    before = cursor()
    moved = None
    try:
        if location(hwnd)[0] == 1:
            notify = user.FindWindowExW(bar, None, "TrayNotifyWnd", None)
            button = user.GetDlgItem(notify, 1502)
            assert notify and button and owner(button) == owner(bar) and user.IsWindowVisible(button)
            send(button, 245)  # BM_CLICK opens the overflow.
            opened = True
            wait_for(lambda: user.IsWindowVisible(popup), "overflow did not open")
            time.sleep(0.25)

        status, x, y = location(hwnd)
        point = w.POINT(x, y)
        toolbar = user.WindowFromPoint(point)
        name = c.create_unicode_buffer(64)
        user.GetClassNameW(w.HWND(toolbar), name, len(name))
        assert status == 0 and name.value == "ToolbarWindow32" and owner(toolbar) == owner(bar)
        assert cursor() == before and user.SetCursorPos(x, y), "desktop is in use"
        moved = (x, y)
        time.sleep(0.15)
        assert cursor() == moved and location(hwnd) == (0, x, y) and user.WindowFromPoint(point) == toolbar
        assert user.ScreenToClient(w.HWND(toolbar), c.byref(point))
        coords = (point.x & 0xffff) | ((point.y & 0xffff) << 16)
        send(toolbar, 0x200, 0, coords)
        send(toolbar, 0x204 if right else 0x201, 2 if right else 1, coords)
        send(toolbar, 0x205 if right else 0x202, 0, coords)
        wait_for(visible, "Explorer did not activate T")
    finally:
        if moved and cursor() == moved:
            user.SetCursorPos(*before)
        if opened and user.IsWindowVisible(popup):
            user.PostMessageW(popup, 256, 27, 0)
