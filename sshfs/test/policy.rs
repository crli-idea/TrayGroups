use super::*;

fn sample(now: Instant) -> Drive {
    Drive::new(
        Target {
            drive: "R:".into(),
            remote: r"\\sshfs.kr\person@office!2222\work".into(),
            volume: r"\Device\Volume{1}\sshfs.kr\person@office!2222\work".into(),
        },
        now,
    )
}
#[test]
fn consecutive_transport_failures_only() {
    let now = Instant::now();
    let mut d = sample(now);
    let cfg = Settings {
        auto_repair: true,
        ..Default::default()
    };
    for code in [0, 5, 1237, -1] {
        d.observe(64);
        d.observe(1460);
        assert!(!d.eligible(cfg, now, false));
        d.observe(code);
        assert_eq!(d.misses, 0);
    }
    for _ in 0..3 {
        d.observe(64);
    }
    assert!(d.eligible(cfg, now, false));
    assert!(!d.eligible(Settings::default(), now, false));
    assert!(d.eligible(Settings::default(), now, true));
    d.target.volume = r"\Device\HarddiskVolume5".into();
    assert!(!d.eligible(cfg, now, true));
}
#[test]
fn cooldown_and_reassignment() {
    let now = Instant::now();
    let mut d = sample(now);
    for delay in [60, 120, 240, 480, 600, 600] {
        d.backoff(now);
        for _ in 0..3 {
            d.observe(64);
        }
        assert!(!d.eligible(Settings::default(), now + Duration::from_secs(delay - 1), true));
        assert!(d.eligible(Settings::default(), now + Duration::from_secs(delay), true));
    }
    d.observe(0);
    assert_eq!(d.cooldown, 60);
    d.observe(64);
    let mut other = d.target.clone();
    other.remote.push('2');
    d.update(other, now);
    assert_eq!(d.misses, 0);
}
#[test]
fn stale_or_invalid_edits_do_not_overwrite() {
    let home = std::env::temp_dir().join(format!("sshfs-test-{}", std::process::id()));
    fs::create_dir(&home).unwrap();
    let path = home.join("config.yml");
    fs::write(&path, "# header\ninterval_seconds: 10 # note\nextra: keep\n").unwrap();
    let mut cfg = Config::load(home.clone()).unwrap();
    let next = Settings {
        interval_seconds: 45,
        ..Default::default()
    };
    cfg.save(next).unwrap();
    let text = fs::read_to_string(&path).unwrap();
    assert!(text.contains("45  # note") && text.contains("extra: keep"));
    assert!(cfg
        .save(Settings {
            failure_threshold: 1,
            ..next
        })
        .is_err());
    fs::write(&path, "auto_repair: true").unwrap();
    assert!(cfg.save(next).is_err());
    assert_eq!(fs::read_to_string(&path).unwrap(), "auto_repair: true");
    fs::remove_file(path).unwrap();
    fs::remove_dir(home).unwrap();
}

#[test]
fn successful_remount_is_not_yet_readable() {
    let now = Instant::now();
    let mut d = sample(now);
    let home = std::env::temp_dir().join(format!("sshfs-recheck-{}", std::process::id()));
    fs::create_dir(&home).unwrap();
    d.finish(&home, &home, Settings::default(), now, true, 0);
    assert_eq!(d.state, "等待复查");
    d.finish(&home, &home, Settings::default(), now, false, 64);
    assert_eq!(d.state, "无法读取");
    d.finish(&home, &home, Settings::default(), now, false, 0);
    assert_eq!(d.state, "正常");
    let log = home.join("logs/sshfs.log");
    assert!(!fs::read_to_string(&log).unwrap().contains("person@"));
    fs::remove_file(log).unwrap();
    fs::remove_dir(home.join("logs")).unwrap();
    fs::remove_dir(home).unwrap();
}

#[test]
fn helper_rejects_a_stale_target_and_wrong_binary() {
    let exe = std::env::current_exe().unwrap();
    let build = exe
        .ancestors()
        .find(|dir| dir.ends_with("build"))
        .unwrap()
        .parent()
        .unwrap();
    let dir = std::env::temp_dir().join(format!("sshfs-io-{}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let home = dir.canonicalize().unwrap();
    let app = home.join("app");
    fs::create_dir(&app).unwrap();
    let helper = app.join("sshfs-io.exe");
    fs::write(&helper, b"untrusted").unwrap();
    let now = Instant::now();
    let mut d = sample(now);
    d.target.drive = "?:".into();
    assert!(matches!(Job::start(&app,&d.target,false),Err(e) if e.kind()==std::io::ErrorKind::InvalidData));
    fs::copy(build.join("sshfs-io.exe"), &helper).unwrap();
    let mut job = Job::start(&app, &d.target, true).unwrap();
    let code = loop {
        if let Some(exit) = job.poll(Instant::now()) {
            break exit;
        }
        std::thread::sleep(Duration::from_millis(10));
    };
    assert_eq!(code, ERROR_RETRY as i32);
    drop(job);
    std::thread::sleep(Duration::from_millis(250));
    fs::remove_file(helper).unwrap();
    fs::remove_dir(app).unwrap();
    fs::remove_dir(home).unwrap();
}
