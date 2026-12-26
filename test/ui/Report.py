"""Generate an offline, self-contained comparison from the recorded runs."""
import base64, json
from statistics import median
from Build import out, src, names

runs=json.loads((out/"samples.json").read_text())
def loc(file,form):
    active=True
    total=0
    for line in (src/file).read_text(encoding="utf-8-sig").splitlines():
        if line in ("#ifdef FORM","#ifndef FORM"):
            active=(line=="#ifdef FORM")==form
        elif line=="#endif" and file in ("Native.cpp","Dialog.rc"):
            active=True
        elif active:
            total+=1
    return total

def mib(b): return round(b/1048576,2)

rows=[]
for n,title,files in zip(names,["Win32 · RC","字段表 · Win32","libui-ng","wxWidgets","Slint · Fluent"],
        [["Native.cpp","Dialog.rc"],["Native.cpp","Dialog.rc"],["Libui.cpp"],["Wx.cpp"],["Slint.cpp","Settings.slint"]]):
    trials=runs[n]
    assert len(trials)==3 and all(len(t)==10 for t in trials)
    assert all(not r["retained"] and not r["runtime"] for t in trials for r in t)
    def series(key):
        return [mib(median(t[i][key] for t in trials)) for i in range(10)]
    keep=[mib(int(x.split()[1])) for x in (out/f"{n}-keep.log").read_text().splitlines() if x.startswith("open ")]
    assert len(keep)==10
    own=(out/n/"sample.dll").stat().st_size
    size=own+((out/n/"slint_cpp.dll").stat().st_size if n=="Slint" else 0)
    row=dict(name=title,loaded=series("idle")[0],opened=series("open"),closed=series("closed")[0],
             unloaded=series("unloaded"),keep=keep,own=mib(own),size=mib(size),
             lines=sum(loc(f,n=="Form") for f in files+["Fields.h"]),deferred=sum(r["deferred"] for t in trials for r in t))
    print(row)
    row["image"]=base64.b64encode((out/f"{n}.png").read_bytes()).decode()
    rows.append(row)

template=(src/"Report.html").read_text(encoding="utf-8-sig")
(out/"index.html").write_text(template.replace("/*DATA*/[]",json.dumps(rows,ensure_ascii=False)),encoding="utf-8")
