"""Use a temporary distribution and a genuine higher-version manager binary."""
from pathlib import Path
import sys,time,subprocess as sp,tempfile,json,hashlib,shutil
repo=Path(__file__).resolve().parents[2]
old,new=[Path(p).resolve() for p in sys.argv[1:]]
def version(path):
    return json.loads(sp.check_output([path,'--version']))['version']
def wait(f):
    start=time.monotonic()
    while time.monotonic()-start<25:
        try:
            if f():return
        except (OSError,sp.SubprocessError,KeyError):pass
        time.sleep(.2)
    raise AssertionError(list((root/'data/update').rglob('*')))
def ph(*args):
    r=sp.check_output([cli,*args,'--json'],timeout=8,stderr=sp.DEVNULL)
    return json.loads(r)
def ready():return ph('status','update')['state']=='ready'
def history():return ph('call','update','update.history')
with tempfile.TemporaryDirectory(dir=repo/'target/test') as tmp:
    root=Path(tmp)
    sp.run([sys.executable,repo/'bundle.py',old,root,'--plugins','cli','control','update','--accept-defaults'],check=True,stdout=sp.DEVNULL)
    cli=root/'plugins/cli/ph.exe'
    src=root/'source'
    src.mkdir()
    shutil.copy2(new,src/'plughelm.exe')
    v=version(new)
    assert version(old)!=v
    raw=json.dumps(dict(id='manager',version=v,protocol=2,platform='windows-x64',
        files=[dict(path='plughelm.exe',sha256=hashlib.sha256(new.read_bytes()).hexdigest())])).encode()
    (src/'manager.json').write_bytes(raw)
    policy=dict(source=str(src),sha256=hashlib.sha256(raw).hexdigest())
    first=sp.Popen([root/'plughelm.exe','daemon'],cwd=root)
    try:
        wait(ready)
        ph('config','set','update','manager',json.dumps(policy))
        config=(root/'config.yml').read_bytes()
        assert ph('update','manager','--yes')['queued']
        first.wait(timeout=12)
        assert first.returncode==0
        wait(lambda:ready() and '已完成替换' in history())
        assert version(root/'plughelm.exe')==v
        assert config==(root/'config.yml').read_bytes()
        print("PASS manager upgrade, restarted update service, retained config",v)
        assert ph('rollback','manager','--yes')['queued']
        wait(lambda:ready() and history().count('已完成替换')==2)
        assert (root/'plughelm.exe').read_bytes()==old.read_bytes()
        print("PASS manager rollback",version(old))
    finally:
        if first.poll() is None:
            try:first.wait(timeout=23)
            except sp.TimeoutExpired:pass
        try:ph('exit','--yes')
        except sp.SubprocessError:pass
        time.sleep(1)
        if first.poll() is None:
            first.terminate()
            first.wait(5)
