def check(host):
    host.ask("enable", "wallpaper", revision=0)
    assert host.ask("status", "wallpaper")["state"] == "stopped"
    info = host.call("wallpaper.list")
    assert info["monitors"]
    first = info["monitors"][0]
    print("displays", [(s["width"], s["height"]) for s in info["monitors"]])
    config = {"monitors": {first["id"]: "resources/wallpaper_4717x2984.jpg"}}
    assert host.ask("commit", "wallpaper", revision=1, patch=config)["applied"] == 2
    preview = host.call("wallpaper.preview")
    assert preview["matched"] and not preview["applied"]
    assert first["current"] == preview["monitors"][0]["current"]
    config["monitors"][first["id"]] = "missing.jpg"
    host.ask("commit", "wallpaper", revision=2, patch=config)
    host.call("wallpaper.apply", "plugin:image_missing")
    assert first["current"] == host.call("wallpaper.list")["monitors"][0]["current"]
    print("PASS dynamic wallpaper discovery, decode, preview and reject missing file")
