"""Exercise the public manager against disposable packages. Never touch live mappings."""
import argparse
import json
import queue
import runpy
import shutil
import subprocess as sp
import tempfile
import threading
from pathlib import Path

if not __debug__:
    raise RuntimeError("assertions required")
repo = Path(__file__).resolve().parents[1]
release = repo / "target" / "release"
build = repo / "target" / "test"
build.mkdir(parents=True, exist_ok=True)


class Session:
    def __init__(self, proc, root, desktop):
        self.proc, self.root, self.desktop = proc, root, desktop
        self.seq = 0
        self.replies = queue.Queue()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.proc.stdout:
            self.replies.put(json.loads(line))

    def ask(self, op, plugin="", error=None, **fields):
        self.seq += 1
        msg = dict(op=op, id=self.seq, plugin=plugin, **fields)
        self.proc.stdin.write(json.dumps(msg).encode() + b"\n")
        self.proc.stdin.flush()
        reply = self.replies.get(timeout=9)
        assert reply["id"] == self.seq and reply.get("error") == error, (op, reply.get("error"), error)
        return reply.get("result")

    def call(self, command, error=None):
        return self.ask("call", command=command, error=error)

    def stage(self, name, patch):
        self.ask("stage", name, revision=0, patch=patch)
        self.ask("enable", name, revision=1)
        assert self.ask("start", name)["revision"] == 3


def run(host, names):
    assert host.ask("list") == []
    for name in names:
        pkg = host.root / "plugins" / name
        pkg.mkdir(parents=True)
        binary = "drive-watch" if name == "sshfs" else name
        shutil.copy2(release / (binary + ".exe"), pkg)
        shutil.copy2(repo / name / "plugin.yml", pkg)
        if name == "wallpaper":
            shutil.copytree(repo / name / "resources", pkg / "resources")
    installed = host.ask("refresh")
    assert {row["id"] for row in installed} == set(names)
    assert all(not r["enabled"] and "installed" in r for r in installed)
    for name in names:
        runpy.run_path(str(repo / name / "test" / "check.py"))["check"](host)
    if set(names) == set(services):
        for name in ("capture", "sshfs"):
            assert host.ask("start", name)["ready"]
        before = host.ask("status", "capture")["instance"]
        assert host.call("capture.pause")["paused"]
        assert host.call("wallpaper.list")["monitors"]
        assert not host.call("sshfs.status")["automatic"]
        assert host.ask("stop", "wallpaper")["stopped"]
        assert host.ask("status", "capture")["instance"] == before
        assert host.call("capture.status")["paused"]
        assert host.ask("status", "sshfs")["state"] == "ready"
        print("PASS isolated lifecycle with all three services running")


services = ("capture", "wallpaper", "sshfs")
parser = argparse.ArgumentParser()
parser.add_argument("manager", type=Path, help="path to plughelm.exe")
parser.add_argument("plugins", nargs="*", help="capture, wallpaper, sshfs (default: all)")
parser.add_argument("--desktop", action="store_true")
args = parser.parse_args()
if not args.manager.is_file():
    parser.error("provide the path to a built PlugHelm executable")
if set(args.plugins) - set(services):
    parser.error("unknown plugin; choose capture, wallpaper or sshfs")
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root = Path(tmp)
    proc = sp.Popen([args.manager.resolve(), "--root", root, "serve"], stdin=sp.PIPE, stdout=sp.PIPE)
    try:
        run(Session(proc, root, args.desktop), args.plugins or services)
    finally:
        proc.stdin.close()
        assert proc.wait(timeout=10) == 0
