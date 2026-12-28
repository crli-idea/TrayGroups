import time
from pathlib import Path


def check(host):
    host.stage("capture", {"output_directory": "Captures", "file_name_format": "'fixed'"})
    assert host.call("capture.status")["interval_minutes"] == 10
    assert host.call("capture.pause")["paused"]
    assert not (host.root / "Captures").exists()
    for patch in ({"interval_minutes": 0}, {"file_name_format": "../outside"}):
        assert host.ask("status", "capture")["revision"] == 3
        reason = next(iter(patch))
        host.ask("commit", "capture", error="plugin:" + reason, revision=3, patch=patch)
    if host.desktop:
        from PIL import Image
        for filename in ("fixed.png", "fixed_2.png"):
            result = host.call("capture.now")
            path = Path(result["file"])
            assert path.name == filename and path.parent.name == time.strftime("%Y-%m-%d")
            assert path.parent.parent.samefile(host.root / "Captures")
            with Image.open(path) as image:
                image.load()
                assert image.size == (result["width"], result["height"])
                assert image.mode == "RGB" and image.getbbox()
        print("PASS real PNG decoded", image.size, "screens", result["monitors"])
    assert host.call("capture.resume")["paused"] is False
    assert host.ask("stop", "capture")["stopped"]
    print("PASS capture settings, validation, pause and stop")
