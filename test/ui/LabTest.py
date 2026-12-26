"""End-to-end proof using the test host, its actual dialog and a disposable YAML file."""
import json, os, shutil, subprocess, tempfile
from pathlib import Path
from Build import out, src, root, call, flags

with tempfile.TemporaryDirectory(dir=out) as work:
    d = Path(work)
    exe = d/"CaptureLab.exe"
    call(*flags, "-DLAB_TEST", "-municode", src/"Lab.cpp", root/"src/config/Profile.cpp","host.o","-o",exe,"-lyaml")
    path = d/"capture-demo.yml"

    def invoke(*args, code=0, action=0):
        proc = subprocess.run([exe,*args],cwd=d,env=dict(os.environ,LAB_ACTION=str(action)),timeout=8,capture_output=True)
        assert proc.returncode == code, (args,proc)
        assert not (proc.stdout if code else proc.stderr)
        return json.loads(proc.stderr if code else proc.stdout)

    assert invoke("schema")[0]["max"]==1440
    assert invoke("show")["interval_minutes"]=="10"
    assert not invoke("set","--dry-run","interval_minutes=15")["saved"] and not path.exists()
    assert invoke("set","interval_minutes=17")["saved"]
    assert invoke("show")["interval_minutes"]=="17"
    invoke("edit",code=3)
    print("PASS without GUI: schema, defaults, dry-run and persisted CLI edit")

    path.write_text(path.read_text(encoding="utf8")+"  other:\n    enabled: false # preserve\n",encoding="utf8")
    original=path.read_bytes()
    for value in ("0","1441","a","12x"):
        assert invoke("set","output_directory=foo","interval_minutes="+value,code=2)["error"]=="interval_minutes"
    invoke("set","unknown=1",code=2)
    invoke("set","interval_minutes=5","interval_minutes=7",code=2)
    assert path.read_bytes()==original
    print("PASS invalid batch, unknown and duplicate keys make no writes")

    (d/"Form").mkdir()
    shutil.copy2(out/"Form/sample.dll",d/"Form")
    assert invoke("edit",action=2)["cancelled"] and path.read_bytes()==original
    assert invoke("edit",action=1)["saved"]
    after=invoke("show")
    assert after["interval_minutes"]=="25" and after["output_directory"]=="D:\\测试"
    assert invoke("set","interval_minutes=1440")["saved"]
    assert invoke("edit",action=2)["cancelled"] and invoke("show")["interval_minutes"]=="1440"
    assert "enabled: false # preserve" in path.read_text(encoding="utf8")
    print("PASS CLI -> dialog -> CLI, Unicode, cancel and unrelated YAML preservation")

    def race(same_plugin):
        env = dict(os.environ, LAB_ACTION="1", LAB_SYNC="1")
        with subprocess.Popen([exe,"edit"],cwd=d,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE) as dialog:
            try:
                assert dialog.stdout.readline().strip() == b"ready"
                if same_plugin:
                    assert invoke("set","interval_minutes=29")["saved"]
                else:
                    path.write_bytes(path.read_bytes().replace(b"false # preserve", b"true # preserve"))
                out_data, error = dialog.communicate(input=b"\n",timeout=8)
            finally:
                if dialog.poll() is None:
                    dialog.kill()
        if same_plugin:
            assert dialog.returncode == 4 and json.loads(error)["code"] == 4
            assert invoke("show")["interval_minutes"] == "29"
        else:
            assert dialog.returncode == 0 and json.loads(out_data)["saved"]
            assert b"true # preserve" in path.read_bytes() and invoke("show")["interval_minutes"] == "25"

    race(True)
    race(False)
    print("PASS concurrent edits: stale dialog rejected, unrelated changes merged")
