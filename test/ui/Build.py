"""Build the isolated samples. All binaries and dependencies stay under test/build/ui."""
from pathlib import Path
from subprocess import run
import os, shutil, sys

src = Path(__file__).resolve().parent
root = src.parents[1]
out = src.parent / "build/ui"
out.mkdir(exist_ok=True, parents=True)
os.chdir(out)
names = ["Win32","Form","libui","wx","Slint"]
flags = ["g++","-std=c++20","-DUNICODE","-D_UNICODE","-D_WIN32_WINNT=0x0A00","-Os","-s","-static","-I"+str(root/"src/common")]

def call(*args):
    run(args, check=True)

def libs(text):
    return ["-l"+s for s in text.split()]

def build(name):
    d = out/name
    d.mkdir(exist_ok=True)
    dll = d/"sample.dll"
    opts = flags + ["-shared","-o",dll]
    if name in ["Win32","Form"]:
        defs = ["-DFORM"] if name=="Form" else []
        call("windres","-c","65001",*defs,src/"Dialog.rc","-o",name+".o")
        call(*opts,*defs,src/"Native.cpp",name+".o","-luser32")
    elif name=="libui":
        call(*opts,"-I"+str(next(out.glob("libui-ng-*"))),src/"Libui.cpp","libui-build/meson-out/libui.a",
             *libs("user32 kernel32 gdi32 comctl32 uxtheme msimg32 comdlg32 d2d1 dwrite ole32 oleaut32 oleacc uuid windowscodecs"))
    elif name=="wx":
        call(*opts,"-Iwx/mingw64/lib/wx/include/msw-unicode-static-3.2","-Iwx/mingw64/include/wx-3.2",
             "-D__WXMSW__",src/"Wx.cpp","-Lwx/mingw64/lib","-Wl,--start-group",
             *libs("wx_mswu_core-3.2 wx_baseu-3.2 wxjpeg-3.2 wxpng-3.2 wxtiff-3.2 wxzlib-3.2 wxregexu-3.2 lzma pcre2-16 z png16 jpeg tiff Lerc jbig webp deflate zstd"),
             "-Wl,--end-group",*libs("kernel32 user32 gdi32 comdlg32 winspool winmm shell32 shlwapi comctl32 ole32 oleaut32 uuid rpcrt4 advapi32 version ws2_32 wininet oleacc uxtheme msimg32"))
    else:
        build_slint(d)

def build_slint(d):
    import subprocess
    finder = Path(os.environ["ProgramFiles(x86)"])/"Microsoft Visual Studio/Installer/vswhere.exe"
    vs = subprocess.check_output([finder,"-latest","-products","*","-requires",
                                  "Microsoft.VisualStudio.Component.VC.Tools.x86.x64","-property","installationPath"],text=True).strip()
    vc = Path(vs)/"VC/Auxiliary/Build/vcvars64.bat"
    call("slint/bin/slint-compiler.exe","--style","fluent","-o","Settings.h",src/"Settings.slint")
    shutil.copy2("slint/lib/slint_cpp.dll",d)
    script = f'''@echo off
call "{vc}" >nul
cl /nologo /EHsc /std:c++20 /O1 /MD /LD /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I. /Islint/include/slint /I"{root}/src/common" "{src}/Slint.cpp" slint/lib/slint_cpp.dll.lib /Fe:Slint/sample.dll /link /IMPLIB:sample.lib
'''
    Path("msvc.cmd").write_text(script)
    call("cmd.exe","/d","/c","msvc.cmd")

def main():
    (out/"host.rc").write_text('1 24 "'+(root/"resources/TrayGroups.manifest").as_posix()+'"\n')
    call("windres","host.rc","-o","host.o")
    call(*flags,src/"Host.cpp","host.o","-o","bench.exe","-lgdi32","-lcomctl32","-lpsapi")
    for n in sys.argv[1:] or names:
        if n not in names: raise ValueError(n)
        build(n)
        print("Built",n,flush=True)
    if "Form" in (sys.argv[1:] or names):
        call(*flags,"-municode",src/"Lab.cpp",root/"src/config/Profile.cpp","host.o","-o","CaptureLab.exe","-lyaml")

if __name__ == "__main__":
    main()
