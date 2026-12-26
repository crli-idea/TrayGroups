"""Record raw measurements and separate screenshots. Use --preview NAME for a manual dialog."""
from pathlib import Path
from subprocess import run
import json, os, sys
from Build import out, names

def launch(name, mode=""):
    folder=out/name
    env=dict(os.environ, SLINT_BACKEND="winit-software", UI_PHOTO="1" if mode=="photo" else "")
    if mode!="photo":
        del env["UI_PHOTO"]
    result=run([out/"bench.exe",mode],cwd=folder,env=env,timeout=35 if mode!="preview" else None,capture_output=True)
    log=result.stdout.decode("utf8","replace")
    if result.returncode or "PASS" not in log:
        raise RuntimeError(f"{name}: {result.returncode:#x}\n{log}\n{result.stderr!r}")
    return log

def photo(name):
    from PIL import Image
    order="rgba" if name=="Slint" else "bgra"
    raw=out/name/("client."+order)
    raw.unlink(missing_ok=True)
    launch(name,"photo")
    with raw.open("rb") as f:
        size=tuple(map(int,f.readline().split()))
        im=Image.frombytes("RGB",size,f.read(),"raw",order.upper()[:3]+"X")
        if max(b-a for a,b in im.getextrema())<5:
            raise ValueError(f"{name}: blank window")
        im.save(out/(name+".png"))

def measure(name, i):
    text=launch(name)
    (out/f"{name}-{i}.log").write_text(text)
    rows=[]
    for line in text.splitlines():
        key,*data=line.split()
        if key=="PASS": continue
        if key=="base": base=int(data[0])
        if key=="idle": rows.append({"base":base})
        if key!="base":
            rows[-1][key]=int(data[0])
            if len(data)==4:
                rows[-1][key+"_gdi"]=int(data[2])
                rows[-1][key+"_user"]=int(data[3])
    assert len(rows)==10 and all("open" in r and not r["retained"] for r in rows)
    print(name,i,[round(r["open"]/2**20,2) for r in rows],flush=True)
    return rows

if __name__=="__main__":
    if "--preview" in sys.argv:
        name=sys.argv[2]
        if name not in names: raise ValueError(name)
        launch(name,"preview")
    elif "--keep" in sys.argv:
        for n in names:
            log=launch(n,"keep")
            (out/f"{n}-keep.log").write_text(log)
            print(n,[round(int(line.split()[1])/2**20,2) for line in log.splitlines() if line.startswith("open ")],flush=True)
    elif "--photos" in sys.argv:
        for name in names: photo(name)
    else:
        samples={n:[] for n in names}
        for i in range(3):
            for n in names[i:]+names[:i]:
                samples[n].append(measure(n,i))
                (out/"samples.json").write_text(json.dumps(samples,indent=2))
