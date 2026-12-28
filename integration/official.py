"""Use staged binaries, temporary settings, no personal tray or mounts."""
from pathlib import Path
import json, os, sys, tempfile, subprocess as sp, time, shutil, hashlib

repo=Path(__file__).resolve().parents[1]
release=repo/'target/release'
manager=Path(sys.argv[1]).resolve()
build=repo/'target/test'
build.mkdir(parents=True,exist_ok=True)

def ph(*args,fail=False):
    r=sp.run([cli,*args,"--json"],capture_output=True,timeout=15)
    assert (r.returncode!=0)==fail,(args,r.stdout,r.stderr)
    return json.loads(r.stdout)
def call(cmd,**params):
    return ph("call","update",cmd,json.dumps(params))
def wait(f):
    end=time.monotonic()+10
    while time.monotonic()<end:
        v=f()
        if v:return v
        time.sleep(.1)
    raise AssertionError("timeout: "+str(f))
def job(op,plugin):
    assert call('update.'+op,plugins=[plugin],confirmed=True)['queued']
    wait(lambda:not call('update.list')['busy'])
    return next(r for r in call('update.list')['items'] if r['id']==plugin)
def make_package(key,folder,binary,version="0.1.0"):
    src=repo/key
    dst=folder/(key+'-'+version)
    dst.mkdir()
    name=key+'.exe'
    (dst/name).write_bytes(binary)
    (dst/'plugin.yml').write_text((src/'plugin.yml').read_text('utf8').replace('0.1.0',version),encoding='utf8')
    index=dict(id=key,version=version,platform="windows-x64",protocol=2,files=[
        dict(path=p.name,asset=p.relative_to(folder).as_posix(),sha256=hashlib.sha256(p.read_bytes()).hexdigest()) for p in dst.iterdir()])
    raw=json.dumps(index).encode()
    (folder/(key+'.json')).write_bytes(raw)
    return {"source":str(folder),"sha256":hashlib.sha256(raw).hexdigest()}

def test_groups():
    assert [g['id'] for g in ph('tree')['tree']['groups']]==['plughelm','traygroups']
    ph("group","create","traygroups/desktop/work","工作")
    ph("group","assign","capture","traygroups/desktop/work")
    v=ph("tree")["tree"]["groups"][1]["groups"][0]
    assert v["plugins"]==["tray","wallpaper"] and v['groups'][0]['plugins']==['capture'],v
    old=(root/'config.yml').read_bytes()
    ph("group","move","traygroups/desktop","traygroups/desktop/work",fail=True)
    assert (root/'config.yml').read_bytes()==old
    ph("group","enable","traygroups/desktop/work","--yes")
    ph("group","start","traygroups/desktop/work","--yes")
    assert ph("status","capture")["state"]=="ready"
    ph("group","restart","traygroups/desktop/work","--yes")
    ph("config","set","capture","interval_minutes","37")
    assert ph("call","capture","capture.status")["interval_minutes"]==37
    ph("group","stop","traygroups/desktop/work","--yes")
    ph("group","delete","traygroups/desktop/work")
    assert ph('status','capture')['enabled']
    print("PASS nested group edit/atomic rejection, enable/start/restart/apply/stop, delete retains members")

def test_updates():
    src=root/'source'
    src.mkdir()
    policy=make_package("wallpaper",src,(release/'wallpaper.exe').read_bytes())
    def set_policy(key,value):
        ph("config","set","update","plugins",json.dumps({key:value}))
    set_policy('wallpaper',{**policy,'sha256':'0'*64})
    assert job('install','wallpaper')['error']=='hash_mismatch'
    assert not (root/'plugins/wallpaper').exists()
    set_policy("wallpaper",policy)
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
    key=Ed25519PrivateKey.generate()
    sig=key.sign((src/"wallpaper.json").read_bytes())
    signed={"public_key":key.public_key().public_bytes_raw().hex(),"source":str(src)}
    set_policy("wallpaper",signed)
    (src/"wallpaper.sig").write_bytes(bytes(64))
    assert job("install","wallpaper")["error"]=="invalid_signature"
    assert not (root/"plugins/wallpaper").exists()
    (src/"wallpaper.sig").write_bytes(sig)
    assert job('install','wallpaper')['current']=="0.1.0"
    assert not ph('status','wallpaper')['enabled']
    ph("auto","wallpaper","on","--yes")
    assert ph("config","get","update")["node"]["settings"]["plugins"]["wallpaper"]["auto_update"]
    ph("group","auto","traygroups/desktop","off","--yes")
    assert not ph("config","get","update")["node"]["settings"]["plugins"]["wallpaper"]["auto_update"]
    assert job('remove','wallpaper')['current'] is None
    assert job('rollback','wallpaper')['current']=='0.1.0'
    print('PASS hash and signature rejection, signed install disabled, remove, rollback')
    ph("start","capture")
    bad=make_package("capture",src,b"not an application","0.2.0")
    set_policy("capture",{**bad,"pin":"0.1.0"})
    assert job("apply","capture")["error"]=="version_pinned"
    set_policy("capture",bad)
    assert '已回滚' in job('apply','capture')['error']
    assert ph('status','capture')['state']=='ready'
    assert ph('call','capture','capture.status')['interval_minutes']==37
    print('PASS version pin, failed upgrade recovered exact running configuration')
    ph('stop','capture')

with tempfile.TemporaryDirectory(dir=build) as tmp:
    root=Path(tmp)
    sp.run([sys.executable,repo/'bundle.py',manager,root,'--plugins','cli','control','update','capture','--accept-defaults'],check=True,stdout=sp.DEVNULL)
    cli=root/'plugins/cli/ph.exe'
    with sp.Popen([root/'plughelm.exe','serve','--local'],stdin=sp.PIPE,stdout=sp.PIPE) as proc:
        proc.stdin.write(b'{"op":"list","id":1}\n')
        proc.stdin.flush()
        assert json.loads(proc.stdout.readline())['result']
        try:
            wait(lambda:ph('status','update')['state']=='ready')
            test_groups()
            test_updates()
        finally:
            proc.stdin.write(b'{"op":"exit","id":2}\n')
            proc.stdin.flush()
            assert proc.wait(timeout=12)==0
