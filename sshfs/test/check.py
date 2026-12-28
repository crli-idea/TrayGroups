def check(host):
    host.stage("sshfs", {"auto_repair": False})
    result = host.call("sshfs.check")
    assert not result["automatic"]
    assert all(i["state"] != "repairing" for i in result["drives"])
    for remote in (r"\\host\share", r"\\host@SSL\DavWWWRoot", r"\\sshfs\user@host"):
        host.ask("commit", "sshfs", revision=3, patch={"drive": "R:", "remote": remote},
            error="plugin:mapping")
    assert host.ask("status", "sshfs")["revision"] == 3
    assert host.ask("stop", "sshfs")["stopped"]
    print("PASS SSHFS discovery in monitor-only mode, refused unrelated providers")
