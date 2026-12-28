"""Actual Win32 controls in a disposable installation, no installed tray needed."""
from pathlib import Path
import ctypes as c, json, subprocess as sp, sys, tempfile, time
repo=Path(__file__).resolve().parents[1]
build=repo/'target/test'
build.mkdir(parents=True,exist_ok=True)
user=c.windll.user32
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
user.GetWindowThreadProcessId.argtypes=[H,c.POINTER(c.c_ulong)]
def window(s):return user.FindWindowW("PlugHelm.View","PlugHelm · "+s)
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
    assert btn and user.IsWindowVisible(btn),id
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
def test():
    assert not window("插件管理") and not window("安装与更新")
    wait(lambda:ph('status','update')['state']=='ready',"update")
    ph('enable','capture')
    ph('start','capture')
    before=ph("status","capture")["instance"]
    ph("call","control","control.open",'{"select":"capture"}')
    w=owned("插件管理","control")
    wait(lambda:get(w,101),'capture field')
    print('DETAIL',read(w,2),read(w,3))
    if '--memory' in sys.argv:
        import subprocess
        ids=[proc.pid]+[row['pid'] for row in ph('list') if row.get('pid')]
        script="Get-CimInstance Win32_PerfFormattedData_PerfProc_Process | Where-Object { $_.IDProcess -in @("+','.join(map(str,ids))+") } | Select-Object Name,IDProcess,@{Name='PrivateMiB'; Expression={[math]::Round($_.WorkingSetPrivate/1MB,2)}}"
        subprocess.run(['powershell.exe','-NoProfile','-Command',script],check=True)
    assert read(w,101)=="10"
    assert get(w,229) and user.IsWindowVisible(get(w,229))
    write(w,101,"21")
    click(w,21)
    assert ph("call","capture","capture.status")['interval_minutes']==21,read(w,4)
    write(w,101,"32")
    click(w,23)
    wait(lambda:ph("status","control")["state"]=="stopped","control exit")
    assert ph("call","capture","capture.status")['interval_minutes']==21
    print("PASS native apply and cancel, demand UI exit")
    ph("call","control","control.open",'{"select":"update"}')
    w=owned("插件管理","control")
    wait(lambda:get(w,400) and send(get(w,400),395)>0,'embedded list')
    click(w,406)
    assert user.IsWindowVisible(get(w,422))
    click(w,406)
    click(w,401)
    close(w)
    wait(lambda:ph("status","control")["state"]=="stopped","control exit")
    assert ph("status","capture")["instance"]==before
    print("PASS embedded updates and X, capture still running")
    ph("call","update","update.open")
    w=owned("安装与更新","update")
    wait(lambda:get(w,400) and send(get(w,400),395)>0,'standalone list')
    wait(lambda:read(w,416)=="24","schedule initialized")
    write(w,416,"12")
    assert read(w,416)=="12"
    click(w,407)
    wait(lambda:ph("config","get","update")["node"].get("settings",{}).get("check_hours")==12,"save schedule: "+read(w,420))
    assert ph("config","get","update")["node"].get("settings",{}).get("check_hours")==12,read(w,420)
    click(w,401)
    click(w,406)
    assert user.IsWindowVisible(get(w,422))
    click(w,406)
    close(w)
    assert ph("status","update")["state"]=="ready"
    print("PASS standalone update center, saved schedule, history, X, worker survives")
    ph("call","control","control.open")
    w=owned("插件管理","control")
    wait(lambda:user.IsWindowVisible(get(w,24)),"group controls")
    write(w,30,"team")
    write(w,31,"团队")
    click(w,24)
    assert ph("tree")["tree"]["groups"][0]["groups"][0]["name"]=="团队",read(w,4)
    click(w,20)
    tree=get(w,1)
    # Drag the first child of the official group onto its sibling.
    item_height=send(tree,0x111C)
    assert item_height>0
    a,b=[55|((item_height*n+item_height//2)<<16) for n in (2,1)]
    send(tree,513,1,a)
    send(tree,512,1,b)
    send(tree,514,0,b)
    wait(lambda:ph('tree')['tree']['groups'][0]['groups'][0]['plugins']==['control'],'tree drag')
    print('PASS native tree drag moved control to nested group')
    click(w,22)
    wait(lambda:not window("插件管理"),"OK")
    print("PASS native group creation, refresh and OK")
    wait(lambda:ph("status","control")["state"]=="stopped","closed")
    ph("call","control","control.open",'{"select":"capture"}')
    w=owned("插件管理","control")
    for i,state in [(15,"ready"),(14,"ready"),(13,"stopped"),(11,"stopped"),(10,"stopped"),(12,"ready")]:
        click(w,i)
        wait(lambda:ph("status","capture")["state"]==state,"lifecycle "+str(i))
        if i==11:assert not ph("status","capture")["enabled"]
        if i==10:assert ph("status","capture")["enabled"]
    close(w)
    print("PASS lifecycle toolbar: reload, restart, stop, disable, enable, start")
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
