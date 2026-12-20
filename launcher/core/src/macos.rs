//! Launch the matching signed local game bundle. Let its Finder entry point
//! own Metal options, account isolation, chat and online roster validation.
use crate::{config::Config, paths, updater};
use std::collections::BTreeMap;
use std::io::Write;
use std::path::PathBuf;
use std::process::{Child, Command, Stdio};
use std::sync::OnceLock;

fn entry() -> PathBuf {
    paths::exe_dir().join("../Helpers/RinkSide.app/Contents/MacOS/RinkSide")
}

pub fn start(cfg: &Config, env: &BTreeMap<String, String>) -> Result<Child, String> {
    let game = PathBuf::from(&cfg.install_dir).join("game");
    if !cfg.installed() {
        return Err("Choose a complete NHL Legacy installation.".into());
    }
    let mut cmd = Command::new(entry());
    cmd.arg("--launcher-session").stdin(Stdio::piped());
    for (key, _) in std::env::vars_os() {
        let k = key.to_string_lossy();
        if k.starts_with("NHL_") || k.starts_with("RINKSIDE_") {
            cmd.env_remove(key);
        }
    }
    cmd.env("RINKSIDE_GAME", game);
    let mut data = Vec::new();
    if env.contains_key("NHL_ONLINE") {
        let ticket = env
            .get("NHL_ONLINE_TICKET")
            .filter(|s| !s.is_empty())
            .ok_or("RinkSide did not issue a game ticket. Sign in again.")?;
        if cfg.server.trim_end_matches('/') != crate::config::DEFAULT_SERVER {
            return Err("Use the standalone Mac client for private servers.".into());
        }
        data = serde_json::to_vec(&serde_json::json!({
          "ticket":ticket,"token":cfg.token,"id":cfg.id_name(),"name":cfg.username,
          "server":crate::config::DEFAULT_SERVER,"version":updater::release_version(&paths::exe_dir())
        })).map_err(|e| e.to_string())?;
    }
    let mut child = cmd
        .spawn()
        .map_err(|e| format!("Cannot start the bundled RinkSide Mac game: {e}"))?;
    let mut pipe = child
        .stdin
        .take()
        .ok_or("Cannot open the Mac game session")?;
    if pipe.write_all(&data).is_err() {
        let _ = child.kill();
        let _ = child.wait();
        return Err("Cannot pass the session to the Mac game.".into());
    }
    Ok(child)
}

// Read only the digest from the same helper the standalone Mac client uses.
pub fn device_header() -> Option<&'static str> {
    static HEADER: OnceLock<Option<String>> = OnceLock::new();
    HEADER
        .get_or_init(|| {
            let output = Command::new(entry())
                .arg("--launcher-device-header")
                .output()
                .ok()?;
            if !output.status.success() {
                return None;
            }
            let text = String::from_utf8(output.stdout).ok()?;
            let digest = text.trim().strip_prefix("v1;smb=")?;
            (digest.len() == 32 && digest.bytes().all(|b| b.is_ascii_hexdigit()))
                .then(|| text.trim().to_owned())
        })
        .as_deref()
}

// A legacy Finder installation may have its own symlinks to another disk.
// Give the launcher a separate mod folder. Never move or update the source.
pub fn link_existing(cfg: &mut Config) -> std::io::Result<()> {
    let support = dirs::data_dir()
        .ok_or(std::io::ErrorKind::NotFound)?
        .join("RinkSide Mac");
    let src = PathBuf::from(std::fs::read_to_string(support.join("game-path.txt"))?.trim())
        .canonicalize()?;
    if !src.join("_compiled/db/nhlng.db").is_file() || !src.join("default.xex").is_file() {
        return Ok(());
    }
    let root = paths::config_dir().join("Linked installation");
    let dest = root.join("game");
    std::fs::create_dir_all(&dest)?;
    for item in std::fs::read_dir(&src)? {
        let item = item?;
        let name = item.file_name();
        let s = name.to_string_lossy();
        if s.starts_with('.') || s.eq_ignore_ascii_case("_mods") || s.eq_ignore_ascii_case("mods") {
            continue;
        }
        let link = dest.join(&name);
        if link.is_symlink() && std::fs::read_link(&link)? == item.path() {
            continue;
        }
        std::os::unix::fs::symlink(item.path(), link)?;
    }
    cfg.install_dir = root.to_string_lossy().into_owned();
    cfg.save();
    Ok(())
}
