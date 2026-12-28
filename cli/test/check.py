"""Exercise the public local client; pass a manager and release directory."""
import json, os, subprocess as sp,sys,tempfile,time
from pathlib import Path
repo=Path(__file__).resolve().parents[2]
build=repo/"target/test"
build.mkdir(parents=True,exist_ok=True)
suffix=".exe" if os.name=="nt" else ""
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root=Path(tmp)
    sp.run([sys.executable,repo/'bundle.py',sys.argv[1],root,'--release',sys.argv[2],'--plugins','cli','--accept-defaults'],check=True,stdout=sp.DEVNULL)
    ph=root/'plugins'/'cli'/('ph'+suffix)
    with sp.Popen([root/('plughelm'+suffix),'serve','--local'],stdin=sp.PIPE,stdout=sp.PIPE) as host:
        host.stdin.write(b'{"op":"list","id":1}\n')
        host.stdin.flush()
        assert json.loads(host.stdout.readline())['result'][0]['enabled']
        def run(*args,fail=False):
            r=sp.run([ph,*args,'--json'],capture_output=True,timeout=12)
            assert bool(r.returncode)==fail,(args,r.stdout,r.stderr)
            return json.loads(r.stdout)
        try:
            assert len(run('list'))==1
            tree=run('tree')
            assert tree['tree']['groups'][0]['id']=='plughelm',tree
            assert run('group','stop','traygroups/desktop',fail=True)['error'].startswith('use --yes')
            before=(root/'config.yml').read_bytes()
            assert run('group','stop','traygroups/desktop','--dry-run',fail=True)[0]['error']=='missing_plugin'
            assert before==(root/'config.yml').read_bytes()
            assert 'ph list' in run('call','cli','cli.help')
            print('PASS ph session, nested tree, subset, confirmation, preview, managed command')
        finally:
            host.stdin.write(b'{"op":"exit","id":2}\n')
            host.stdin.flush()
            assert host.wait(10)==0
