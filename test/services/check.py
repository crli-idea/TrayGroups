"""Exercise the public manager against disposable packages. Never touch live mappings."""
import argparse
import json
import queue
import shutil
import subprocess as sp
import tempfile
import threading
import time
from pathlib import Path

if not __debug__:
    raise RuntimeError("assertions required")
repo = Path(__file__).resolve().parents[2]
release = repo / "target" / "release"
build = repo / "target" / "test"
build.mkdir(parents=True, exist_ok=True)


def ask(op, plugin="", error=None, **fields):
    global seq
    seq += 1
    msg = dict(op=op, id=seq, plugin=plugin, **fields)
    proc.stdin.write(json.dumps(msg).encode() + b"\n")
    proc.stdin.flush()
    reply = replies.get(timeout=9)
    assert reply["id"] == seq and reply.get("error") == error, (op, reply.get("error"), error)
    return reply.get("result")


def call(command, error=None):
    return ask("call", command=command, error=error)


def stage(name, patch):
    ask("stage", name, revision=0, patch=patch)
    ask("enable", name, revision=1)
    assert ask("start", name)["revision"] == 3


def capture():
    stage("capture", {"output_directory": "Captures", "file_name_format": "'fixed'"})
    assert call("capture.status")["interval_minutes"] == 10
    assert call("capture.pause")["paused"]
    assert not (root / "Captures").exists()
    for patch in ({"interval_minutes": 0}, {"file_name_format": "../outside"}):
        assert ask("status", "capture")["revision"] == 3
        reason = next(iter(patch))
        ask("commit", "capture", error="plugin:" + reason, revision=3, patch=patch)
    if args.desktop:
        from PIL import Image
        for filename in ("fixed.png", "fixed_2.png"):
            result = call("capture.now")
            path = Path(result["file"])
            assert path.name == filename and path.parent.name == time.strftime("%Y-%m-%d")
            assert path.parent.parent.samefile(root / "Captures")
            with Image.open(path) as image:
                image.load()
                assert image.size == (result["width"], result["height"])
                assert image.mode == "RGB" and image.getbbox()
        print("PASS real PNG decoded", image.size, "screens", result["monitors"])
    assert call("capture.resume")["paused"] is False
    assert ask("stop", "capture")["stopped"]
    print("PASS capture settings, validation, pause and stop")


def wallpaper():
    ask("enable", "wallpaper", revision=0)
    assert ask("status", "wallpaper")["state"] == "stopped"
    info = call("wallpaper.list")
    assert info["monitors"]
    first = info["monitors"][0]
    print("displays", [(s["width"], s["height"]) for s in info["monitors"]])
    config = {"monitors": {first["id"]: "resources/wallpaper_4717x2984.jpg"}}
    assert ask("commit", "wallpaper", revision=1, patch=config)["applied"] == 2
    preview = call("wallpaper.preview")
    assert preview["matched"] and not preview["applied"]
    assert first["current"] == preview["monitors"][0]["current"]
    config["monitors"][first["id"]] = "missing.jpg"
    ask("commit", "wallpaper", revision=2, patch=config)
    call("wallpaper.apply", "plugin:image_missing")
    assert first["current"] == call("wallpaper.list")["monitors"][0]["current"]
    print("PASS dynamic wallpaper discovery, decode, preview and reject missing file")


def sshfs():
    stage("sshfs", {"auto_repair": False})
    result = call("sshfs.check")
    assert not result["automatic"]
    assert all(i["state"] != "repairing" for i in result["drives"])
    for remote in (r"\\host\share", r"\\host@SSL\DavWWWRoot", r"\\sshfs\user@host"):
        ask("commit", "sshfs", revision=3, patch={"drive": "R:", "remote": remote},
            error="plugin:mapping")
    assert ask("status", "sshfs")["revision"] == 3
    assert ask("stop", "sshfs")["stopped"]
    print("PASS SSHFS discovery in monitor-only mode, refused unrelated providers")


def run(names):
    assert ask("list") == []
    for name in names:
        pkg = root / "plugins" / name
        pkg.mkdir(parents=True)
        binary = "drive-watch" if name == "sshfs" else name
        shutil.copy2(release / (binary + ".exe"), pkg)
        shutil.copy2(repo / "plugins" / name / "plugin.yml", pkg)
        if name == "wallpaper":
            shutil.copytree(repo / "plugins" / name / "resources", pkg / "resources")
    installed = ask("refresh")
    assert {row["id"] for row in installed} == set(names)
    assert all(not r["enabled"] and "installed" in r for r in installed)
    for name in names:
        tests[name]()
    if set(names) == set(tests):
        for name in ("capture", "sshfs"):
            assert ask("start", name)["ready"]
        before = ask("status", "capture")["instance"]
        assert call("capture.pause")["paused"]
        assert call("wallpaper.list")["monitors"]
        assert not call("sshfs.status")["automatic"]
        assert ask("stop", "wallpaper")["stopped"]
        assert ask("status", "capture")["instance"] == before
        assert call("capture.status")["paused"]
        assert ask("status", "sshfs")["state"] == "ready"
        print("PASS isolated lifecycle with all three services running")


tests = {"capture": capture, "wallpaper": wallpaper, "sshfs": sshfs}
parser = argparse.ArgumentParser()
parser.add_argument("manager", type=Path, help="path to plughelm.exe")
parser.add_argument("plugins", nargs="*", help="capture, wallpaper, sshfs (default: all)")
parser.add_argument("--desktop", action="store_true")
args = parser.parse_args()
if not args.manager.is_file():
    parser.error("provide the path to a built PlugHelm executable")
if set(args.plugins) - tests.keys():
    parser.error("unknown plugin; choose capture, wallpaper or sshfs")
seq = 0
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root = Path(tmp)
    proc = sp.Popen([args.manager.resolve(), "--root", root, "serve"], stdin=sp.PIPE, stdout=sp.PIPE)
    replies = queue.Queue()

    def read():
        for line in proc.stdout:
            replies.put(json.loads(line))

    threading.Thread(target=read, daemon=True).start()
    try:
        run(args.plugins or list(tests))
    finally:
        proc.stdin.close()
        assert proc.wait(timeout=10) == 0
