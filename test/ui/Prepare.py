"""Download pinned Windows test dependencies without changing the project toolchain."""
import hashlib, os, shutil, sys, tarfile, zstandard
from Build import src, out, call

commit = "43ba1ef553c8993a43a67f1ce6e35983a2660d8c"
urls = {"slint.exe": "https://github.com/slint-ui/slint/releases/download/v1.19.1/Slint-cpp-1.19.1-win64-MSVC-AMD64.exe",
        "libui.tar.gz": f"https://codeload.github.com/libui-ng/libui-ng/tar.gz/{commit}"}
for line in (src/"hashes.txt").read_text().splitlines():
    digest, name = line.split()
    p = out/name
    if not p.exists():
        part = p.stem
        if part in ("msw","common","msw-libs","common-libs"):
            part = f"wxwidgets3.2-{part}-3.2.10-1"
        url=urls.get(name, f"https://repo.msys2.org/mingw/mingw64/mingw-w64-x86_64-{part}-any.pkg.tar.zst")
        call("curl.exe","-fsSL","--retry","2","--max-time","120",url,"-o",name)
    if hashlib.sha256(p.read_bytes()).hexdigest()!=digest:
        raise RuntimeError(f"Checksum mismatch: {name}")
    if name.endswith(".zst"):
        with zstandard.ZstdDecompressor().stream_reader(p.open("rb")) as stream:
            with tarfile.open(fileobj=stream,mode="r|") as tar:
                tar.extractall(out/"wx",filter="data")
    elif name.endswith(".gz"):
        with tarfile.open(p) as tar:
            tar.extractall(out,filter="data")
    else:
        call(shutil.which("7z") or r"C:\Environment\7-Zip\7z.exe","x","-y",name,"-oslint","bin","include","lib")
os.environ.update(CC="gcc",CXX="g++",PYTHONPATH=str(out/"py"))
if not (out/"py/mesonbuild").exists():
    call(sys.executable,"-m","pip","install","--target","py","--no-deps","meson==1.8.3")
if not (out/"libui-build/build.ninja").exists():
    call(sys.executable,"-m","mesonbuild.mesonmain","setup","libui-build","libui-ng-"+commit,
         "--buildtype=release","--default-library=static","-Dtests=false","-Dexamples=false")
call("ninja","-C","libui-build","-j2")
