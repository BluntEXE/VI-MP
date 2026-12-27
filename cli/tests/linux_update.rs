// Exercise the shipped Linux command against disposable releases, not the installed game or network.
#![cfg(target_os = "linux")]

use std::fs;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::DirBuilderExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{SystemTime, UNIX_EPOCH};

struct Fixture(PathBuf);
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn url(path: &Path) -> String {
    let mut out = String::from("file://");
    for &b in path.as_os_str().as_bytes() {
        if b.is_ascii_alphanumeric() || b"-._~/".contains(&b) {
            out.push(char::from(b));
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

fn hash(path: &Path) -> String {
    let out = Command::new("sha256sum").arg("--").arg(path).output().unwrap();
    assert!(out.status.success());
    String::from_utf8(out.stdout).unwrap().split_whitespace().next().unwrap().to_string()
}

#[test]
fn simultaneous_offline_updates_preserve_other_transactions_and_reject_bad_bytes() {
    let root = std::env::temp_dir().canonicalize().unwrap().join(format!("vimp-test {}-{}",
        std::process::id(), SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_nanos()));
    fs::DirBuilder::new().mode(0o700).create(&root).unwrap();
    let _fixture = Fixture(root.clone());
    let pack = root.join("pack");
    let tmp = root.join("temp");
    fs::create_dir_all(&pack).unwrap();
    fs::create_dir_all(tmp.join("vimp-update")).unwrap();
    fs::write(tmp.join("vimp-update/unrelated"), "other transaction").unwrap();
    fs::write(pack.join("vimp"), "fixture: not a runnable client").unwrap();
    fs::write(pack.join("mod.toml"), "updated fixture metadata").unwrap();
    let asset = "VI-MP-client-v9.9.9-linux-x64.tar.gz";
    let archive = root.join(asset);
    assert!(Command::new("tar").arg("-czf").arg(&archive).arg("-C").arg(&pack)
        .args(["vimp", "mod.toml"]).status().unwrap().success());
    let mut checks = Vec::new();
    for (name, ok) in [("a", true), ("b", true), ("bad", false)] {
        let install = root.join(name);
        fs::create_dir_all(&install).unwrap();
        let exe = install.join("vimp");
        fs::copy(env!("CARGO_BIN_EXE_vimp"), &exe).unwrap();
        fs::write(install.join("config.ini"), "[vimp]\n").unwrap();
        let catalog = install.join("test-release.json");
        let digest = if ok { hash(&archive) } else { "0".repeat(64) };
        fs::write(&catalog, format!(r#"{{"tag_name":"v9.9.9","assets":[{{"name":"{asset}","digest":"sha256:{digest}","size":{},"browser_download_url":"{}"}}]}}"#,
            archive.metadata().unwrap().len(), url(&archive))).unwrap();
        let child = Command::new(&exe).args(["update", "--force"])
            .env("VIMP_UPDATE_URL", url(&catalog)).env("VIMP_CONFIG", install.join("config.ini"))
            .env("HOME", &install).env("TMPDIR", &tmp).env_remove("DISPLAY").env_remove("WAYLAND_DISPLAY")
            .stdout(Stdio::piped()).stderr(Stdio::piped()).spawn().unwrap();
        checks.push((install, ok, child));
    }
    for (dir, ok, child) in checks {
        let out = child.wait_with_output().unwrap();
        assert_eq!(out.status.success(), ok, "{}", String::from_utf8_lossy(&out.stderr));
        assert_eq!(fs::read_to_string(dir.join("config.ini")).unwrap(), "[vimp]\n");
        if ok {
            assert_eq!(fs::read(dir.join("vimp")).unwrap(), b"fixture: not a runnable client");
            assert!(dir.join("client.sha256").is_file());
        } else {
            assert_eq!(hash(&dir.join("vimp")), hash(Path::new(env!("CARGO_BIN_EXE_vimp"))));
            assert!(!dir.join("client.sha256").exists());
        }
    }
    assert_eq!(fs::read(tmp.join("vimp-update/unrelated")).unwrap(), b"other transaction");
    assert_eq!(fs::read_dir(tmp).unwrap().count(), 1, "private stages must also be removed on rejection");
}
