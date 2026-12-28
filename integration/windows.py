"""GPUI workbench and standalone native controls in a disposable installation, no installed tray needed."""
from pathlib import Path
import ctypes as c, json, subprocess as sp, sys, tempfile, time
repo=Path(__file__).resolve().parents[1]
build=repo/'target/test'
build.mkdir(parents=True,exist_ok=True)
user=c.windll.user32
user.SetThreadDpiAwarenessContext(c.c_void_p(-4))
H=c.c_void_p
user.FindWindowW.argtypes=[c.c_wchar_p,c.c_wchar_p]
user.FindWindowW.restype=H
user.GetDlgItem.argtypes=[H,c.c_int]
user.GetDlgItem.restype=H
user.SendMessageW.argtypes=[H,c.c_uint,c.c_size_t,c.c_ssize_t]
user.SendMessageW.restype=c.c_ssize_t
user.PostMessageW.argtypes=user.SendMessageW.argtypes
user.GetWindowTextW.argtypes=[H,c.c_wchar_p,c.c_int]
user.IsWindowVisible.argtypes=[H]
user.IsWindowEnabled.argtypes=[H]
user.GetWindowThreadProcessId.argtypes=[H,c.POINTER(c.c_ulong)]
def window(s):
    return user.FindWindowW("Zed::Window" if s=="插件管理" else "PlugHelm.View","PlugHelm · "+s)
def wait(f,name):
    end=time.monotonic()+7
    while time.monotonic()<end:
        v=f()
        if v:return v
        time.sleep(.08)
    raise AssertionError(name)
def send(h,msg,w=0,l=0):return user.SendMessageW(h,msg,w,l)
def get(h,id):return user.GetDlgItem(h,id)
def click(h,id):
    btn=get(h,id)
    assert btn and user.IsWindowVisible(btn) and user.IsWindowEnabled(btn),id
    send(btn,245)
    time.sleep(.18)
def read(h,id):
    b=c.create_unicode_buffer(1024)
    send(get(h,id),13,len(b),c.addressof(b))
    return b.value
def write(h,id,s):
    b=c.create_unicode_buffer(s)
    assert send(get(h,id),12,0,c.addressof(b))
def ph(*args):
    r=sp.run([cli,*args,"--json"],capture_output=True,timeout=8)
    assert r.returncode==0,(args,r.stdout)
    return json.loads(r.stdout)
def owned(title,plugin):
    h=wait(lambda:window(title),title)
    pid=c.c_ulong()
    user.GetWindowThreadProcessId(h,c.byref(pid))
    wait(lambda:user.IsWindowVisible(h),"window visible")
    time.sleep(.12)
    assert pid.value==ph("status",plugin)["pid"]
    return h
def close(h):
    assert user.PostMessageW(h,16,0,0)
    wait(lambda:not user.IsWindowVisible(h),"close")
def confirm_button(w,id,answer=1):
    btn=get(w,id)
    assert user.IsWindowVisible(btn) and user.IsWindowEnabled(btn),id
    assert user.PostMessageW(btn,245,0,0)
    user.GetLastActivePopup.argtypes=[H]
    user.GetLastActivePopup.restype=H
    dialog=wait(lambda:(d:=user.GetLastActivePopup(w)) and d!=w and d,"confirmation")
    click(dialog,answer)
    wait(lambda:not user.IsWindowVisible(dialog),"dialog closed")

def packages(w):
    import hashlib
    folder=root/"local packages"
    folder.mkdir()
    dst=folder/"wallpaper.exe"
    dst.write_bytes((repo/"target/release/wallpaper.exe").read_bytes())
    (folder/"plugin.yml").write_bytes((repo/"wallpaper/plugin.yml").read_bytes())
    files=[{"path":p.name,"asset":p.name,"sha256":hashlib.sha256(p.read_bytes()).hexdigest()} for p in folder.iterdir()]
    raw=json.dumps(dict(id="wallpaper",version="0.1.0",platform="windows-x64",protocol=2,files=files)).encode()
    (folder/"wallpaper.json").write_bytes(raw)
    def item():
        return next(r for r in ph("call","update","update.list")["items"] if r["id"]=="wallpaper")
    rows=ph("call","update","update.list")["items"]
    n=next(i for i,r in enumerate(rows) if r["id"]=="wallpaper")
    assert send(get(w,400),0x186,n)==n
    send(w,273,400|(1<<16),get(w,400))
    wait(lambda:user.IsWindowVisible(get(w,402)),"install button")
    assert not user.IsWindowVisible(get(w,404))
    click(w,424)
    assert "wallpaper" in read(w,419)
    write(w,410,str(folder))
    write(w,414,"bad")
    click(w,407)
    assert "64" in read(w,420)
    write(w,414,hashlib.sha256(raw).hexdigest())
    click(w,407)
    click(w,401)
    wait(lambda:item().get("latest")=="0.1.0","checked package")
    confirm_button(w,402,2)
    assert item()["current"] is None
    confirm_button(w,402)
    wait(lambda:item()["current"]=="0.1.0" and user.IsWindowVisible(get(w,404)),"installed")
    confirm_button(w,403)
    wait(lambda:item()["message"]=="已是最新","no upgrade")
    confirm_button(w,404)
    wait(lambda:item()["current"] is None and user.IsWindowVisible(get(w,405)),"uninstalled")
    confirm_button(w,405)
    wait(lambda:item()["current"]=="0.1.0","restored")
    print("PASS local package: invalid policy, check, cancel, install, current, uninstall, rollback")

def desk(w):
    # Target this isolated HWND only. GPUI handles hit-testing, not synthetic control IDs.
    user.GetDpiForWindow.argtypes=[H]
    scale=user.GetDpiForWindow(w)/96
    def post(msg,a,l):
        assert user.PostMessageW(w,msg,a,l)
        time.sleep(.05)
    def tap(x,y,right=False):
        point=round(x*scale)+(round(y*scale)<<16)
        post(512,0,point)
        post(516 if right else 513,2 if right else 1,point)
        post(517 if right else 514,0,point)
        time.sleep(.32)
    def enter(text):
        for ch in text:post(258,ord(ch),1)
        time.sleep(.15)
    def status():return ph("status","capture")
    time.sleep(.6)
    tap(573,26)
    enter("capture")
    tap(350,322,True)
    tap(997,427)
    wait(lambda:status()["enabled"],"enable from details")
    tap(1010,614)
    wait(lambda:status()["state"]=="ready","start")
    instance=status()["instance"]
    tap(1010,658)
    wait(lambda:status().get("instance")!=instance and status()["state"]=="ready","restart")
    tap(1016,475)
    tap(1040,331)
    enter("1")
    tap(1000,576)
    wait(lambda:ph("call","capture","capture.status")["interval_minutes"]==101,"save")
    tap(1016,475)
    tap(1040,331)
    enter("0")
    tap(1015,670)
    assert ph("call","capture","capture.status")["interval_minutes"]==101
    tap(1016,614)
    wait(lambda:status()["state"]=="stopped","stop")
    tap(1016,566)
    wait(lambda:not status()["enabled"],"disable")
    print("PASS GPUI context, enable/start/restart/settings/cancel/stop/disable")
    tap(126,75)
    tap(817,148)
    tap(300,665)
    enter("group create team Team")
    tap(825,662)
    wait(lambda:any(g["id"]=="team" for g in ph("tree")["tree"]["groups"]),"integrated CLI")
    tap(210,72)
    tap(995,249)
    tap(990,331)
    assert status()["installed"]["version"]=="0.1.0"
    tap(995,249)
    tap(995,282)
    wait(lambda:not (root/"plugins/capture").exists(),"GPUI uninstall")
    time.sleep(1)
    tap(990,286)
    tap(990,285)
    wait(lambda:(root/"plugins/capture/capture.exe").is_file(),"GPUI rollback")
    assert not status()["enabled"]
    close(w)
    wait(lambda:ph("status","control")["state"]=="stopped","idle after close")
    assert ph("status","update")["state"]=="ready"
    print("PASS GPUI ph command, cancel uninstall, remove, rollback, close and idle")

def test():
    assert not window("插件管理") and not window("安装与更新")
    wait(lambda:ph("status","update")["state"]=="ready","update")
    ph("call","control","control.open")
    w=owned("插件管理","control")
    ph("call","control","control.open")
    assert owned("插件管理","control")==w
    desk(w)
    ph("call","control","control.open",'{"select":"capture"}')
    close(owned("插件管理","control"))
    wait(lambda:ph("status","control")["state"]=="stopped","reopen then close")
    ph("call","update","update.open")
    w=owned("安装与更新","update")
    wait(lambda:get(w,400) and send(get(w,400),395)>0,'standalone list')
    click(w,424)
    wait(lambda:read(w,416)=="24","schedule initialized")
    write(w,416,"12")
    assert read(w,416)=="12"
    click(w,407)
    wait(lambda:ph("config","get","update")["node"].get("settings",{}).get("check_hours")==12,"save schedule: "+read(w,420))
    assert ph("config","get","update")["node"].get("settings",{}).get("check_hours")==12,read(w,420)
    click(w,401)
    assert "来源" in read(w,420)
    click(w,425)
    click(w,406)
    assert user.IsWindowVisible(get(w,422))
    click(w,425)
    packages(w)
    close(w)
    assert ph("status","update")["state"]=="ready"
    print("PASS standalone update center, saved schedule, history, X, worker survives")
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root=Path(tmp)
    sp.run([sys.executable,repo/'bundle.py',sys.argv[1],root,'--plugins','cli','control','update','capture','--accept-defaults'],check=True,stdout=sp.DEVNULL)
    cli=root/'plugins/cli/ph.exe'
    with sp.Popen([root/'plughelm.exe','serve','--local'],stdin=sp.PIPE,stdout=sp.PIPE) as proc:
        proc.stdin.write(b'{"op":"list","id":1}\n')
        proc.stdin.flush()
        assert json.loads(proc.stdout.readline())['result']
        try:test()
        finally:
            proc.stdin.write(b'{"op":"exit","id":2}\n')
            proc.stdin.flush()
            assert proc.wait(timeout=12)==0
