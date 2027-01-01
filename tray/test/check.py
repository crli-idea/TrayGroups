"""Temporary Windows shell icons and a real PlugHelm Manager, never personal rules."""
import ctypes as c
import json
import os
from pathlib import Path
import queue
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import threading
import time

user=c.windll.user32
user.SetProcessDPIAware()
base=Path(os.environ["CARGO_TARGET_DIR"]) / "test" if "CARGO_TARGET_DIR" in os.environ else None
if base: base.mkdir(parents=True, exist_ok=True)
APP="crli.tray-manager"

def wait(test,why,seconds=6):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        if value:=test():return value
        time.sleep(.06)
    raise AssertionError(why)

def stage(root,core,library):
    for name in ["plughelm.exe","plughelm-runtime.exe"]:
        shutil.copy2(core/name,root)
    import yaml
    manifest=Path(__file__).resolve().parents[1]/'plugin.yml'
    spec=yaml.safe_load(manifest.read_bytes());spec['path']=manifest.parent.name
    group=dict(id='crli',name='Tools',children=[spec]);path=Path('crli')/spec['path']
    package=root/'plugins'/path;package.mkdir(parents=True)
    home=root/'data'/path;home.mkdir(parents=True)
    (root/'data/plugin.yml').write_text(json.dumps(dict(children=[group])))
    shutil.copy2(library,package/"tray_manager.dll")

class Manager:
    def __init__(self,root):
        self.seq=0
        self.proc=sp.Popen([root/"plughelm.exe"],stdin=sp.PIPE,stdout=sp.PIPE)
        rows=json.loads(self.call(1))
        assert len(rows)==1 and rows[0]["status"]=="ready",rows
        self.pid=int(self.call(2))
    def call(self,op,action=""):
        self.seq+=1
        data=(APP+"/"+action).encode() if action else b""
        self.proc.stdin.write(struct.pack(">2sBBII",b"PH",1,op,self.seq,len(data))+data)
        self.proc.stdin.flush()
        header=self.proc.stdout.read(12)
        assert len(header)==12,(op,self.proc.poll())
        _,_,status,i,size=struct.unpack(">2sBBII",header)
        reply=self.proc.stdout.read(size)
        assert status==128 and i==self.seq,(op,action,reply)
        return reply
    def close(self):
        self.call(4)
        assert self.proc.wait(6)==0

def receiver(proc,events):
    for line in proc.stdout:
        events.put(tuple(map(int,line.split())))

def select_guid(h,fixture):
    listing=user.GetDlgItem(h,1)
    # Reestablish keyboard focus after rebuilding the list.
    user.SendMessageW(listing,256,35,0)
    user.SendMessageW(listing,256,36,0)
    for i in range(user.SendMessageW(listing,0x1004,0,0)):
        wait(lambda:user.SendMessageW(listing,0x100c,-1,2)==i,"select row")
        time.sleep(.045)
        text=c.create_unicode_buffer(600)
        user.SendMessageW(user.GetDlgItem(h,3),13,len(text),text)
        if text.value.endswith("Tray fixture 1") and fixture.name=="fixture.exe":
            # Click another visible row, then reselect the fixture by mouse messages.
            header=user.SendMessageW(listing,0x101f,0,0)
            rect=(c.c_long*4)()
            assert user.GetWindowRect(header,rect)
            start=rect[3]-rect[1]
            assert user.GetClientRect(listing,rect)
            top=user.SendMessageW(listing,0x1027,0,0)
            page=user.SendMessageW(listing,0x1028,0,0)
            step=(rect[3]-start)//page
            def mouse(y):
                point=40|(y<<16)
                user.PostMessageW(listing,513,1,point)
                user.PostMessageW(listing,514,0,point)
                time.sleep(.1)
            mouse(start+(step//2 if i!=top else 3*step//2))
            assert user.SendMessageW(listing,0x100c,-1,2)!=i
            for dy in range(0,step*2,3):
                mouse(start+(i-top)*step+step//2-dy)
                if user.SendMessageW(listing,0x100c,-1,2)==i:break
            user.SendMessageW(user.GetDlgItem(h,3),13,len(text),text)
            assert text.value.endswith("Tray fixture 1")
            return
        user.SendMessageW(listing,256,40,0)
    raise AssertionError("GUID fixture not selectable")

def exercise(root,fixture,events,receiver_hwnd):
    data=root/'data/crli/tray'
    data.mkdir(parents=True,exist_ok=True)
    group=data/"config.yml"
    restore=data/"restore.json"
    path=str(fixture).lower()
    group.write_text(json.dumps(dict(fold=False,groups={"ambiguous":[dict(path=path)]})))
    host=Manager(root)
    try:
        host.call(5,"resume")
        assert not restore.exists()
        def editor(): return user.FindWindowW("#32770", "设置分组 · TrayGroups")
        def popup(): return user.FindWindowW("TrayGroups.Panel", None)
        assert not editor() and not popup(), "no settings or icon grid before first use"
        keys=dict(fold=True,groups={"sample":[{"path":path,"class":"traygroups.fixture","id":n} for n in (71,73)]})
        group.write_text(json.dumps(keys))
        host.call(5,"refresh")
        def owned():
            return json.loads(restore.read_bytes()) if restore.exists() else []
        assert [r["id"] for r in owned()]==[71],owned()
        print("PASS collision and original hidden icon excluded")
        taskbar=user.FindWindowW("Shell_TrayWnd",None)
        area=user.FindWindowExW(taskbar,0,"TrayNotifyWnd",None)
        button=user.GetDlgItem(area,1502)
        overflow=user.FindWindowW("NotifyIconOverflowWindow",None)
        if overflow and user.IsWindowVisible(button):
            if not user.IsWindowVisible(overflow):
                user.SendMessageW(button,0xf5,0,0)
            wait(lambda:user.IsWindowVisible(overflow),"open Explorer overflow")
        host.call(5,"groups")
        grid=wait(popup,"panel before settings")
        assert user.IsWindowVisible(grid) and not user.IsWindowVisible(overflow)
        assert not editor()
        user.SendMessageW(grid,16,0,0)
        wait(lambda:not user.IsWindow(grid),"release first grid")
        assert not editor() and not popup() and [r["id"] for r in owned()]==[71]
        print("PASS headless fold and first panel without settings")
        host.call(5,"settings")
        h=user.FindWindowW("#32770","设置分组 · TrayGroups")
        assert h and user.IsWindowVisible(h)
        assert user.SendMessageW(user.GetDlgItem(h,1),0x1004,0,0)>=3
        select_guid(h,fixture)
        edit=user.GetDlgItem(h,10)
        assert user.IsWindowEnabled(edit)
        inner=user.FindWindowExW(edit,0,"Edit",None)
        assert inner and user.IsWindowEnabled(inner)
        for char in "影音":user.SendMessageW(inner,258,ord(char),0)
        user.SendMessageW(user.GetDlgItem(h,11),0xf5,0,0)
        wait(lambda:len(owned())==2,"save GUID group")
        assert next(r for r in owned() if r["id"]==72)["guid"]
        assert "影音" in group.read_text(encoding="utf8")
        def caption(i):
            buf=c.create_unicode_buffer(512)
            user.SendMessageW(user.GetDlgItem(h,i),13,len(buf),buf)
            return buf.value
        wait(lambda:caption(16)=="已保存分组","confirmation")
        assert caption(10)=="影音"
        # Start with a distinct save confirmation; the refresh is posted asynchronously.
        user.SendMessageW(user.GetDlgItem(h,13),0xf5,0,0)
        wait(lambda:caption(16).startswith("选择已有分组") and caption(3).endswith("Tray fixture 1") and caption(10)=="影音", "refresh hidden hint")
        user.PostMessageW(h,16,0,0)
        def hidden():
            wait(lambda:not user.IsWindowVisible(h),"hide editor")
            assert editor()==h and user.GetDlgItem(h,10)==edit and user.IsWindow(inner)
        def reopen():
            host.call(5,"settings")
            assert editor()==h and user.IsWindowVisible(h) and user.GetDlgItem(h,10)==edit
        hidden()
        assert len(owned())==2
        reopen()
        assert caption(10)=="影音" and user.IsWindowEnabled(edit)
        # The caption comes from the actual list's hint column. Both icons share one process.
        assert caption(3).endswith("Tray fixture 1"), "hidden GUID icon lost its tooltip"
        assert "Tray fixture" not in restore.read_text(), "tips must stay in memory"
        print("PASS hidden tooltip retained after save and reopen")
        assert user.SendMessageW(edit,0x146,0,0)>=2
        assert user.SendMessageW(edit,0x14d,-1,"sample")>=0
        user.SendMessageW(user.GetDlgItem(h,11),0xf5,0,0)
        wait(lambda:caption(16)=="已保存分组" and caption(10)=="sample","pick existing group")
        user.SendMessageW(user.GetDlgItem(h,12),0xf5,0,0)
        wait(lambda:len(owned())==1 and caption(16)=="已取消分组","clear GUID group")
        print("PASS GUID grouping, UTF-8 editor, clear")
        for _ in range(3):
            user.SendMessageW(user.GetDlgItem(h,10),12,0,"尚未保存")
            host.call(5,"settings")
            assert editor()==h and caption(10)=="尚未保存"
            user.SendMessageW(user.GetDlgItem(h,2),0xf5,0,0)
            hidden()
            assert [r["id"] for r in owned()]==[71]
            reopen()
            assert caption(3).endswith("Tray fixture 1") and not caption(10)
        user.PostMessageW(h,16,0,0)
        hidden()
        print("PASS repeated open, activate, discard, restore selection")
        # Change the toolbar while the editor is closed. Reopening must read the new icon.
        assert user.SendMessageW(receiver_hwnd,0x8009,1,0)
        try:
            reopen()
            listing=user.GetDlgItem(h,1)
            user.SendMessageW(listing,256,36,0)
            for _ in range(user.SendMessageW(listing,0x1004,0,0)):
                if caption(3).endswith("New fixture icon"):break
                user.SendMessageW(listing,256,40,0)
            else:raise AssertionError("new icon missing")
            select_guid(h,fixture)
            assert user.SendMessageW(receiver_hwnd,0x800a,0,0)
            user.SendMessageW(user.GetDlgItem(h,13),0xf5,0,0)
            wait(lambda:caption(3).endswith("Updated fixture tip"),"refresh same icon with new tip")
            user.PostMessageW(h,16,0,0)
            hidden()
        finally:
            user.SendMessageW(receiver_hwnd,0x8009,0,0)
        print("PASS changed toolbar and explicit tooltip refresh")
        for action,kind in [(0x202,0x202),(0x203,0x203),(0x205,0x205)]:
            host.call(5,"groups")
            panel=user.FindWindowW("TrayGroups.Panel",None)
            assert panel and user.IsWindowVisible(panel)
            rect=(c.c_long*4)()
            assert user.GetClientRect(panel,rect)
            assert rect[2]==rect[3] and 20<=rect[2]<=256
            point=(rect[2]//2) | ((rect[3]//2)<<16)
            assert user.PostMessageW(panel,action,0,point)
            deadline=time.monotonic()+6
            while True:
                try:
                    msg=events.get(timeout=max(.02,deadline-time.monotonic()))
                except queue.Empty:
                    raise AssertionError((hex(action), "callback timeout",user.IsWindowVisible(panel))) from None
                if msg==(0,kind,71):break
            wait(lambda:not user.IsWindow(panel),"release grid after callback")
            time.sleep(1.7)
            host.call(5,"refresh")
        print("PASS real click, double click and context callbacks")
        host.call(5,"restore")
        assert not restore.exists()
        host.call(5,"resume")
        assert owned()
        hidden()
        host.close()
        assert not user.IsWindow(h) and not user.IsWindow(inner)
        assert not restore.exists()
        print("PASS restore, resume, hidden editor released on exit")
        host=Manager(root)
        assert owned()
        host.proc.kill()
        host.proc.wait()
        wait(lambda:not restore.exists(),"Manager EOF cleanup",10)
        print("PASS Manager disconnect recovery")
        time.sleep(.45)
        host=Manager(root)
        assert owned()
        parent=sp.check_output(["powershell.exe","-NoProfile","-Command",
            f"Get-CimInstance Win32_Process -Filter 'ProcessId={host.pid}' | Select ParentProcessId,ExecutablePath | ConvertTo-Json"])
        child=json.loads(parent)
        assert child["ParentProcessId"]==host.proc.pid
        assert Path(child["ExecutablePath"])==root/"plughelm-runtime.exe"
        runtime=c.windll.kernel32.OpenProcess(1,False,host.pid)
        assert runtime and c.windll.kernel32.TerminateProcess(runtime,9)
        c.windll.kernel32.CloseHandle(runtime)
        host.proc.stdin.close()
        host.proc.wait(10)
        assert owned()
        group.write_text("fold: true\ngroups: {}\n")
        host=Manager(root)
        assert not restore.exists()
        host.close()
        print("PASS Runtime crash and next-start recovery without rules")
    finally:
        if host.proc.poll() is None:
            host.proc.stdin.close()
            host.proc.wait(10)

if __name__=="__main__":
    assert not user.FindWindowW("#32770","设置分组 · TrayGroups")
    with tempfile.TemporaryDirectory(dir=base) as tmp:
        root=Path(tmp)
        stage(root,Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve())
        fixture=root/"fixture.exe"
        sp.run([os.environ.get("CC","gcc"),Path(__file__).with_name("icons.c"),"-o",fixture,"-lshell32","-lole32"],check=True)
        proc=sp.Popen([fixture],stdout=sp.PIPE)
        try:
            h=c.c_void_p(int(proc.stdout.readline().split()[1]))
            events=queue.Queue()
            threading.Thread(target=receiver,args=(proc,events),daemon=True).start()
            exercise(root,fixture,events,h)
        finally:
            user.PostMessageW(h,16,0,0)
            proc.wait(5)
            time.sleep(.3)
