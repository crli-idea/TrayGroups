"""Stage a new distribution without modifying existing installations or enabling plugins silently."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess as sp

repo=Path(__file__).resolve().parent
p=argparse.ArgumentParser()
p.add_argument('manager',type=Path)
p.add_argument('output',type=Path)
p.add_argument('--accept-defaults',action='store_true',help='enable control, cli, update and tray with the permissions below')
p.add_argument('--plugins',nargs='+',default=['control','cli','update','tray','capture','wallpaper','sshfs'] if os.name=='nt' else ['cli'])
p.add_argument('--release',type=Path,default=repo/'target'/'release')
args=p.parse_args()
root=args.output.resolve()
if root.exists() and any(root.iterdir()):
    p.error("a new empty output directory is required")
binaries={'cli':'ph','sshfs':'drive-watch'}
suffix='.exe' if os.name=='nt' else ''
auth={op:['*'] for op in 'list status config preview enable disable start stop restart reload call stage commit refresh exit'.split()}
access={
 'control':{**auth,'idle':['control']},
 'cli':auth,
 'update':{**{k:['*'] for k in ('list','status','refresh','stop','start','exit','info')},'config':['update','control'],'commit':['update'],'call':['update/update.'+op for op in ('list','check','install','apply','remove','rollback','history')]},
 'tray':{'list':['*'],'config':['control','tray'],'call':['control/control.open','update/update.open','cli/cli.open','capture/capture.now','capture/capture.pause','capture/capture.resume','wallpaper/wallpaper.apply','sshfs/sshfs.check'],'exit':['*']}
}
packages=[]
for key in dict.fromkeys(args.plugins):
    if not key.isidentifier() or not key.isascii(): p.error("invalid package id")
    if os.name!='nt' and key!='cli': p.error('Windows package')
    source=repo/key
    entry=args.release/(binaries.get(key,key)+suffix)
    manifest=source/('plugin.yml' if os.name=='nt' else 'plugin.linux.yml')
    if not manifest.is_file() or not entry.is_file(): p.error(f'build {key} first')
    packages.append((key,entry,manifest))
print('Recommended enabled packages and local client access (requires --accept-defaults):')
for key,_,_ in packages:
    if key in access: print(key, json.dumps(access[key]))
root.mkdir(exist_ok=True,parents=True)
manager=root/('plughelm'+suffix)
shutil.copy2(args.manager,manager)
shutil.copytree(repo/'collections',root/'collections')
for key,entry,manifest in packages:
    folder=root/'plugins'/key
    folder.mkdir(parents=True)
    shutil.copy2(manifest,folder/'plugin.yml')
    shutil.copy2(entry,folder)
    for f in ('ui.yml','resources'):
        item=manifest.parent/f
        if item.is_dir(): shutil.copytree(item,folder/f)
        elif item.is_file(): shutil.copy2(item,folder)
def ask(data):
    return json.loads(sp.check_output([manager,'request',json.dumps(data)]))
catalog=json.loads(sp.check_output([manager,'list']))
if any('installed' not in x for x in catalog): raise RuntimeError(catalog)
if args.accept_defaults:
    for key,_,_ in packages:
        if key not in access: continue
        node=ask(dict(op='access',plugin=key,patch=access[key],revision=0))
        ask(dict(op='enable',plugin=key,revision=node['revision']))
print('Start explicitly:',manager,'daemon')
