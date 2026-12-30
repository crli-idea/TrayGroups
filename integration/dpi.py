"""Pass separately built Core and DLL folders. Requires a desktop, no second tray session."""
import ctypes as c
from ctypes import wintypes as wt
import hashlib, json, os, shutil, struct, subprocess as sp, sys, tempfile, time
from pathlib import Path
import yaml

base=Path(__file__).resolve().parents[1]
u=c.windll.user32
u.SetThreadDpiAwarenessContext(c.c_void_p(-4))
def wait(f):
    end=time.monotonic()+7
    while time.monotonic()<end:
        if v:=f():return v
        time.sleep(.05)
    raise AssertionError(f)

def check(root,build,dlls,names):
    for f in ('plughelm.exe','plughelm-runtime.exe'):shutil.copy2(build/f,root)
    provider=root/'plugins'/'unknown'/'app'
    provider.mkdir(parents=True)
    src=root/'dpi.c'
    src.write_text(r"""
#include <stddef.h>
#include <string.h>
typedef struct {const char* name;size_t len;char *output;size_t capacity;size_t *written;} Query;
static int small;
__declspec(dllexport) int plughelm_v1(unsigned op,Query *p,size_t n){
 if(op==2){small=!small;return 0;}
 if(op==5){
    if(n!=sizeof(*p)||p->len!=9||memcmp(p->name,"ui.dpi.v1",9)||p->capacity<3)return 1;
    memcpy(p->output,small?"96":"120",3);*p->written=small?2:3;
 }
 return 0;
}""")
    sp.run([os.environ.get('CC','gcc'),'-shared',src,'-o',provider/'provider.dll'],check=True)
    (provider/'plugin.yml').write_text(json.dumps(dict(id='other.scale',name='sample',version='1',abi=1,mode='resident',
        platform='windows',entry='provider.dll',queries=['ui.dpi.v1'],actions={'toggle':'Toggle'})))
    policy={}
    def add(package,entry):
        def sha(p):return hashlib.sha256((package/p).read_bytes()).hexdigest()
        return dict(manifest=sha('plugin.yml'),module=sha(entry))
    policy['other.scale']=add(provider,'provider.dll')
    tasks=[]
    for name in names:
        app=root/'plugins'/name/'app'
        app.mkdir(parents=True)
        shutil.copy2(base/name/'plugin.yml',app)
        item=yaml.safe_load((app/'plugin.yml').read_bytes())
        shutil.copy2(dlls/item['entry'],app)
        if name=='sshfs':shutil.copy2(dlls/'sshfs-io.exe',app)
        policy[item['id']]=dict(**add(app,item['entry']),access=['call'],bindings={'ui.dpi.v1':'other.scale'})
        title=next(line.split('"')[1] for line in (base/name/'layout.rc').read_text('utf8').splitlines() if line.startswith('CAPTION'))
        tasks.append((name,item['id'],title,app.parent/'data'/'window-dpi'))
    (root/'config.yml').write_text(json.dumps(dict(enabled=policy)))
    monitors=[]
    @c.WINFUNCTYPE(c.c_int,wt.HANDLE,wt.HDC,c.POINTER(wt.RECT),wt.LPARAM)
    def monitor(_,dc,r,data):
        monitors.append((r.contents.left,r.contents.top))
        return True
    u.EnumDisplayMonitors(None,None,monitor,0)
    with sp.Popen([root/'plughelm.exe'],stdin=sp.PIPE,stdout=sp.PIPE) as p:
        seq=0
        def call(op,arg=''):
            nonlocal seq
            seq+=1
            b=arg.encode()
            p.stdin.write(struct.pack('>2sBBII',b'PH',1,op,seq,len(b))+b)
            p.stdin.flush()
            _,_,status,n,size=struct.unpack('>2sBBII',p.stdout.read(12))
            data=p.stdout.read(size)
            assert n==seq and status==128,(arg,data)
            return data
        pid=int(call(2))
        rows=json.loads(call(1))
        assert all(a['status']=='ready' for a in rows),rows
        for name,id,title,file in tasks:
            def window():
                h=0
                while h:=u.FindWindowExW(0,h,'#32770',title):
                    owner=wt.DWORD()
                    u.GetWindowThreadProcessId(h,c.byref(owner))
                    if owner.value==pid and u.IsWindowVisible(h):return h
            call(5,id+'/settings')
            h=wait(window)
            def box(i):return u.GetDlgItem(h,i)
            def size():
                r=wt.RECT()
                assert u.GetClientRect(h,c.byref(r))
                return r.right,r.bottom
            assert all(not box(i) for i in (90,91,92,93)),name
            wait(lambda:u.IsWindowVisible(box(2)))
            original=size()
            assert not file.exists()
            dpis=[]
            for x,y in monitors:
                u.SetWindowPos(h,0,x+40,y+30,0,0,1)
                time.sleep(.2)
                dpis.append(u.GetDpiForWindow(h))
                assert all(abs(a-b)<=2 for a,b in zip(original,size())),(name,size(),original)
                assert u.IsWindowVisible(box(2))
            u.SendMessageW(h,0x20a,8|(120<<16),0)
            assert size()[0]>original[0]
            u.SendMessageW(h,0x20a,8|((-120&65535)<<16),0)
            call(5,'other.scale/toggle')
            u.SendMessageW(h,6,1,0)  # WM_ACTIVATE
            wait(lambda:abs(size()[0]*5-original[0]*4)<=8)
            u.PostMessageW(h,16,0,0)
            wait(lambda:not window())
            call(5,'other.scale/toggle')
            call(5,id+'/settings')
            assert wait(window)==h
            wait(lambda:abs(size()[0]-original[0])<=2)
            assert not file.exists()
            u.PostMessageW(h,16,0,0)
            wait(lambda:not window())
            print('PASS',name,'no local DPI controls or files, zoom, global 120 -> 96 -> 120 on',dpis)
        call(4)
        assert p.wait(7)==0
if __name__=='__main__':
    build,dlls=map(lambda p:Path(p).resolve(),sys.argv[1:3])
    with tempfile.TemporaryDirectory(dir=dlls.parent) as temp:
        check(Path(temp),build,dlls,sys.argv[3:] or ['capture','wallpaper','sshfs','tray'])
