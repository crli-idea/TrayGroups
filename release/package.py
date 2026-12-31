"""Build Windows bundles and emit per-App assets with SHA-256 metadata."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib
import json
import os
import subprocess
import sys
import yaml

plan = json.loads(Path("release/plan.json").read_bytes())
# Respect the same local target-dir as cargo build, including .cargo/config.toml.
target = os.environ.get("CARGO_TARGET_DIR")
if not target and Path(".cargo/config.toml").is_file():
    manifest = Path(next(iter(plan["apps"])), "Cargo.toml")
    metadata = subprocess.check_output(["cargo", "metadata", "--no-deps", "--locked",
                                        "--format-version", "1", "--manifest-path", manifest])
    target = json.loads(metadata)["target_directory"]
out = Path(target or "target") / "dist"
build = out.parent / "release"


def json_text(value):
    return json.dumps(value, ensure_ascii=False, indent="\t") + "\n"


def apps():
    for folder, spec in plan["apps"].items():
        raw = Path(folder, "plugin.yml").read_bytes()
        app = yaml.safe_load(raw)
        assert app["platform"] == "windows"
        yield app, spec, raw, "plugins/" + spec["path"] + "/app/"


def bundle(archive):
    for directory in [*plan["build"], *plan["apps"]]:
        subprocess.run(["cargo", "build", "--release", "--locked", "--manifest-path",
                        directory + "/Cargo.toml"], check=True)
    catalog = {}

    def package(info, files, asset, prefix):
        assert info["id"] not in catalog
        info["files"] = {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}
        manifest = json_text(info)
        catalog[info["id"]] = {"manifest": manifest}
        with ZipFile(out / asset, "x", ZIP_DEFLATED) as part:
            for name, data in files.items():
                part.writestr(prefix + name, data)
            part.writestr("release.json", manifest)

    with ZipFile(archive, "x", ZIP_DEFLATED) as z:
        for path, label in plan["groups"].items():
            z.writestr("plugins/" + path + "/group.yml", "name: " + label + "\n")
        for app, spec, raw, prefix in apps():
            info = {key: app[key] for key in ("id", "version", "platform")}
            files = {"plugin.yml": raw}
            for name in [app["entry"], *spec.get("extra", [])]:
                files[name] = (build / name).read_bytes()
            for name, data in files.items():
                z.writestr(prefix + name, data)
            package(info, files, app["id"] + ".zip", "app/")
    (out / "index.json").write_text(json_text(catalog), encoding="utf8", newline="\n")


if __name__ == "__main__":
    if not __debug__ or len(sys.argv) != 2:
        raise SystemExit("Usage: python release/package.py VERSION")
    out.mkdir(exist_ok=True, parents=True)
    bundle(out / f"{plan['repo']}-{sys.argv[1]}-windows-x64.zip")
