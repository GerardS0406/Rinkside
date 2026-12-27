//! Lifetime playtime on this PC: `<config dir>/playtime.json` (`{"seconds": N}`),
//! counted from each game session the launcher starts. Local only: nothing is
//! sent to the server.

use std::path::{Path, PathBuf};
use std::time::Duration;

use serde_json::Value;

use crate::launcher_log;

/// Lifetime playtime on this PC, in whole seconds.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Playtime {
    pub seconds: u64,
}

/// `<config dir>/playtime.json`.
pub fn path() -> PathBuf {
    crate::paths::config_dir().join("playtime.json")
}

impl Playtime {
    /// Reads the saved total. A missing, unreadable or corrupt file is 0: a stat
    /// must never stop the launcher.
    pub fn load(path: &Path) -> Self {
        let seconds = std::fs::read_to_string(path)
            .ok()
            .and_then(|text| serde_json::from_str::<Value>(text.strip_prefix('\u{feff}').unwrap_or(&text)).ok())
            .and_then(|v| v.get("seconds")?.as_u64())
            .unwrap_or(0);
        Self { seconds }
    }

    /// Writes the total atomically (beside the file and renamed over it), creating
    /// the folder if needed. Errors are ignored, like the settings' save.
    pub fn save(&self, path: &Path) {
        if let Some(dir) = path.parent().filter(|d| !d.as_os_str().is_empty()) {
            let _ = std::fs::create_dir_all(dir);
        }
        if let Ok(text) = serde_json::to_string(&serde_json::json!({ "seconds": self.seconds })) {
            let _ = crate::config::write_private(path, text.as_bytes());
        }
    }

    /// Adds a session's duration (whole seconds; saturates at u64::MAX).
    pub fn add(&mut self, ran: Duration) {
        self.seconds = self.seconds.saturating_add(ran.as_secs());
    }
}

/// How a total reads on the Play page: "42 s", "12 m", "123 h 45 m" ("2 h" when
/// the minutes are 0).
pub fn format(seconds: u64) -> String {
    if seconds < 60 {
        format!("{seconds} s")
    } else if seconds < 3600 {
        format!("{} m", seconds / 60)
    } else {
        let (h, m) = (seconds / 3600, seconds % 3600 / 60);
        if m == 0 {
            format!("{h} h")
        } else {
            format!("{h} h {m} m")
        }
    }
}

/// The seconds a finished session adds: None for a Windows startup failure (the
/// loader stopped the game before it ran: `launcher_log::is_startup_failure`),
/// else the whole seconds it ran. A signal kill (`code` None, Unix) counts.
pub fn session_seconds(ran: Duration, code: Option<i32>) -> Option<u64> {
    match code {
        Some(code) if launcher_log::is_startup_failure(code as u32) => None,
        _ => Some(ran.as_secs()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("rinkside-playtime-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn format_reads_seconds_minutes_and_hours() {
        assert_eq!(format(0), "0 s");
        assert_eq!(format(1), "1 s");
        assert_eq!(format(42), "42 s");
        assert_eq!(format(59), "59 s");
        assert_eq!(format(60), "1 m");
        assert_eq!(format(61), "1 m");
        assert_eq!(format(3599), "59 m");
        assert_eq!(format(3600), "1 h");
        assert_eq!(format(3601), "1 h");
        assert_eq!(format(3660), "1 h 1 m");
        assert_eq!(format(7380), "2 h 3 m");
        assert_eq!(format(360000), "100 h");
        assert_eq!(format(445_500), "123 h 45 m");
        assert_eq!(format(u64::MAX), "5124095576030431 h");
    }

    #[test]
    fn load_missing_or_bad_files_is_zero() {
        let dir = temp_dir("load");
        let p = dir.join("playtime.json");
        assert_eq!(Playtime::load(&p), Playtime { seconds: 0 });
        for bad in [
            "",
            "not json",
            "[]",
            "\"123\"",
            "123",
            "null",
            "{}",
            r#"{"seconds": -5}"#,
            r#"{"seconds": 1.5}"#,
            r#"{"seconds": "123"}"#,
            r#"{"seconds": null}"#,
            r#"{"seconds": true}"#,
            r#"{"seconds": 18446744073709551616}"#,
        ] {
            std::fs::write(&p, bad).unwrap();
            assert_eq!(Playtime::load(&p).seconds, 0, "{bad}");
        }
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn load_reads_seconds_and_ignores_other_fields() {
        let dir = temp_dir("fields");
        let p = dir.join("playtime.json");
        std::fs::write(&p, r#"{"seconds": 123456}"#).unwrap();
        assert_eq!(Playtime::load(&p).seconds, 123456);
        std::fs::write(&p, r#"{"seconds": 7, "sessions": 3, "last_played": "2026-12-26"}"#).unwrap();
        assert_eq!(Playtime::load(&p).seconds, 7);
        std::fs::write(&p, "\u{feff}{\"seconds\": 42}").unwrap();
        assert_eq!(Playtime::load(&p).seconds, 42);
        std::fs::write(&p, r#"{"seconds": 18446744073709551615}"#).unwrap();
        assert_eq!(Playtime::load(&p).seconds, u64::MAX);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn save_and_load_round_trip() {
        let dir = temp_dir("save");
        let p = dir.join("nested").join("playtime.json");
        let pt = Playtime { seconds: 445_500 };
        pt.save(&p);
        assert_eq!(Playtime::load(&p), pt);
        assert_eq!(std::fs::read_to_string(&p).unwrap(), r#"{"seconds":445500}"#);
        assert!(!dir.join("nested").join("playtime.json.tmp").exists(), "no temp file left");
        Playtime { seconds: 1 }.save(&p);
        assert_eq!(Playtime::load(&p).seconds, 1);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn save_errors_are_ignored() {
        let dir = temp_dir("unwritable");
        let file = dir.join("not-a-folder");
        std::fs::write(&file, "x").unwrap();
        Playtime { seconds: 5 }.save(&file.join("playtime.json"));
        assert!(!file.join("playtime.json").exists());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn add_accumulates_whole_seconds_and_saturates() {
        let mut pt = Playtime::default();
        pt.add(Duration::from_secs(90));
        pt.add(Duration::from_millis(1900));
        assert_eq!(pt.seconds, 91);
        pt.add(Duration::from_millis(999));
        assert_eq!(pt.seconds, 91);
        let mut full = Playtime { seconds: u64::MAX - 1 };
        full.add(Duration::from_secs(10));
        assert_eq!(full.seconds, u64::MAX);
    }

    #[test]
    fn session_seconds_skips_startup_failures_only() {
        let ran = Duration::from_secs(12);
        for code in [0xC000_0142u32, 0xC000_0135, 0xC000_007B, 0xC000_0139] {
            assert_eq!(session_seconds(ran, Some(code as i32)), None, "{code:#010X}");
        }
        assert_eq!(session_seconds(ran, Some(0)), Some(12));
        assert_eq!(session_seconds(ran, Some(0xC000_0005u32 as i32)), Some(12));
        assert_eq!(session_seconds(ran, Some(0xC000_0409u32 as i32)), Some(12));
        assert_eq!(session_seconds(ran, Some(0xC000_00FDu32 as i32)), Some(12));
        assert_eq!(session_seconds(ran, Some(-1)), Some(12));
        assert_eq!(session_seconds(ran, None), Some(12));
        assert_eq!(session_seconds(Duration::from_millis(500), Some(0)), Some(0));
    }
}
