use mlua::{Lua, Table, Value};
use std::{
    fs,
    net::{TcpListener, UdpSocket},
    path::{Path, PathBuf},
    process::Command,
};

struct Fixture(PathBuf);
impl Fixture {
    fn new(name: &str) -> Self {
        let root = std::env::temp_dir().join(format!("vimp-check-{}-{name}", std::process::id()));
        fs::create_dir(&root).unwrap();
        Self(root)
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn check(lua: &Lua, dir: &Path, args: &[&str], expected: i32) -> Table {
    let out = Command::new(env!("CARGO_BIN_EXE_vimp-server"))
        .current_dir(dir)
        .arg("check")
        .arg("--json")
        .args(args)
        .output()
        .unwrap();
    assert_eq!(out.status.code(), Some(expected), "{out:?}");
    assert!(out.stderr.is_empty(), "{:?}", out.stderr);
    let stdout = String::from_utf8(out.stdout).unwrap();
    assert_eq!(stdout.lines().count(), 1, "{stdout}");
    assert!(!stdout.contains("DO_NOT_PRINT"), "{stdout}");
    match vimp_server::luaval::json_decode(lua, &stdout).unwrap() {
        Value::Table(t) => t,
        _ => panic!("expected one JSON object"),
    }
}

fn status(t: &Table, key: &str) -> String {
    t.get::<Table>(key).unwrap().get("status").unwrap()
}

#[test]
fn effective_config_resources_no_start_or_secrets() {
    let lua = Lua::new();
    let f = Fixture::new("resources");
    let root = &f.0;
    fs::create_dir(root.join("cfg")).unwrap();
    for name in ["a", "b"] {
        fs::create_dir_all(root.join("chosen/[group]").join(name)).unwrap();
    }
    fs::write(root.join("cfg/server.cfg"), "exec settings.cfg\nensure a\n").unwrap();
    fs::write(root.join("cfg/settings.cfg"), "set vimp_resources absent\nsv_maxclients 50\nsv_password DO_NOT_PRINT\nendpoint_add_udp 127.0.0.1:0\nset sv_master 1\nset sv_masterUrl DO_NOT_PRINT\n").unwrap();
    fs::write(
        root.join("chosen/[group]/a/fxmanifest.lua"),
        "print('DO_NOT_PRINT')\nwarn('DO_NOT_PRINT')\ndependency 'b'\nserver_script 'server.lua'\n",
    )
    .unwrap();
    fs::write(
        root.join("chosen/[group]/a/server.lua"),
        "error('server scripts must not run')",
    )
    .unwrap();
    fs::write(
        root.join("chosen/[group]/b/fxmanifest.lua"),
        "fx_version 'cerulean'\n",
    )
    .unwrap();
    let t = check(
        &lua,
        root,
        &[
            "--cfg",
            "cfg/server.cfg",
            "--max",
            "12",
            "--resources",
            "chosen",
        ],
        0,
    );
    assert_eq!(status(&t, "config"), "loaded");
    assert_eq!(
        t.get::<Table>("config")
            .unwrap()
            .get::<usize>("max_players")
            .unwrap(),
        12
    );
    let names: Vec<String> = t
        .get::<Table>("resolved_resources")
        .unwrap()
        .sequence_values()
        .map(Result::unwrap)
        .collect();
    assert_eq!(names, ["b", "a"]);
    assert_eq!(status(&t, "tcp"), "bindable");
    assert_eq!(status(&t, "udp"), "bindable");
    assert_eq!(fs::read_dir(root).unwrap().count(), 2);
    assert_eq!(fs::read_dir(root.join("cfg")).unwrap().count(), 2); // no logs, keys, bans, DB
}

#[test]
fn bad_config_and_manifests_fail_without_disclosing_values() {
    let lua = Lua::new();
    let f = Fixture::new("errors");
    fs::write(f.0.join("server.cfg"), "exec does-not-exist.cfg").unwrap();
    let t = check(
        &lua,
        &f.0,
        &["--cfg", "server.cfg", "--bind", "127.0.0.1:0"],
        1,
    );
    assert_eq!(status(&t, "config"), "unreadable");
    fs::create_dir_all(f.0.join("resources/a")).unwrap();
    fs::write(
        f.0.join("resources/a/fxmanifest.lua"),
        "dependency 'a'\ndependency 'missing'\nserver_script 'absent.lua'\nerror('DO_NOT_PRINT')",
    )
    .unwrap();
    fs::write(f.0.join("server.cfg"), "ensure a").unwrap();
    let t = check(
        &lua,
        &f.0,
        &["--cfg", "server.cfg", "--bind", "127.0.0.1:0"],
        1,
    );
    let codes: Vec<String> = t
        .get::<Table>("problems")
        .unwrap()
        .sequence_values::<Table>()
        .map(|r| r.unwrap().get("code").unwrap())
        .collect();
    for code in [
        "invalid_manifest",
        "resource_not_found",
        "missing_declared_file",
        "dependency_cycle",
    ] {
        assert!(codes.iter().any(|s| s == code), "{codes:?}");
    }
}

#[test]
fn distinguishes_udp_and_tcp_bind_conflicts_and_releases_sockets() {
    let lua = Lua::new();
    let f = Fixture::new("ports");
    let udp = UdpSocket::bind("127.0.0.1:0").unwrap();
    let addr = udp.local_addr().unwrap().to_string();
    let parsed = check(&lua, &f.0, &["--bind", &addr], 1);
    assert_eq!(status(&parsed, "udp"), "address_in_use");
    assert_eq!(status(&parsed, "tcp"), "bindable");
    let tcp = TcpListener::bind(&addr).unwrap();
    drop(udp);
    let parsed = check(&lua, &f.0, &["--bind", &addr], 1);
    assert_eq!(status(&parsed, "tcp"), "address_in_use");
    assert_eq!(status(&parsed, "udp"), "bindable");
    drop(tcp);
    let parsed = check(&lua, &f.0, &["--bind", &addr], 0);
    assert_eq!(status(&parsed, "config"), "defaults");
    assert_eq!(
        parsed.get::<String>("public_reachability").unwrap(),
        "not_tested"
    );
}

#[test]
fn opt_in_health_bind_probe_detects_external_and_public_listener_collisions() {
    let lua = Lua::new();
    let f = Fixture::new("health");
    let reserved = TcpListener::bind("127.0.0.1:0").unwrap();
    let addr = reserved.local_addr().unwrap();
    let port = addr.port().to_string();
    let public = addr.to_string();

    let legacy = check(&lua, &f.0, &["--bind", "127.0.0.1:0"], 0);
    assert!(matches!(legacy.get::<Value>("health").unwrap(), Value::Nil));

    let busy = check(
        &lua,
        &f.0,
        &["--bind", "127.0.0.1:0", "--health-port", &port],
        1,
    );
    assert_eq!(status(&busy, "tcp"), "bindable");
    assert_eq!(status(&busy, "health"), "address_in_use");
    drop(reserved);

    let collision = check(&lua, &f.0, &["--bind", &public, "--health-port", &port], 1);
    assert_eq!(status(&collision, "tcp"), "bindable");
    assert_eq!(status(&collision, "health"), "address_in_use");

    let free = check(
        &lua,
        &f.0,
        &["--bind", "127.0.0.1:0", "--health-port", &port],
        0,
    );
    assert_eq!(status(&free, "health"), "bindable");
    assert_eq!(
        free.get::<Table>("health")
            .unwrap()
            .get::<String>("local_address")
            .unwrap(),
        public
    );
    assert!(
        TcpListener::bind(addr).is_ok(),
        "preflight never retains the listener"
    );
    assert_eq!(fs::read_dir(&f.0).unwrap().count(), 0);
}

#[test]
fn malformed_cli_is_usage_not_a_report() {
    let out = Command::new(env!("CARGO_BIN_EXE_vimp-server"))
        .args(["check", "--json", "--cfg"])
        .output()
        .unwrap();
    assert_eq!(out.status.code(), Some(2));
    assert!(out.stdout.is_empty());
    assert!(!out.stderr.is_empty());
}
