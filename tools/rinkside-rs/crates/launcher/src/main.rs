//! RinkSide, the NHL Legacy launcher: install the game from your own disc,
//! play online against the community server, profile and friends. Runs on
//! Windows and Linux (the game itself through Proton or wine there).
//!
//! Layout it expects (a release): the launcher beside nhl-legacy-builder and
//! payload/; the game lives in the install folder the player picks.

#![cfg_attr(windows, windows_subsystem = "windows")]

mod app;
mod chrome;
mod installer;
mod jobs;
mod profile;

use std::cell::RefCell;
use std::path::Path;
use std::rc::Rc;
use std::time::Duration;

use rinkside_core::config::Config;
use rinkside_core::{launch, packs, paths, updater};
use slint::ComponentHandle;

slint::include_modules!();

/// Headless: --apply-roster-pack <pack> <install folder> (scripts, tests).
fn apply_roster_pack(pack: &str, install: &str) -> i32 {
    let result = std::fs::read(pack)
        .map_err(|_| "can't read the pack".to_string())
        .and_then(|bytes| packs::apply_roster_pack(&bytes, Path::new(install)));
    match result {
        Ok(()) => 0,
        Err(e) => {
            rfd::MessageDialog::new().set_title("Roster pack").set_description(&e).set_level(rfd::MessageLevel::Error).show();
            1
        }
    }
}

/// NHLLAUNCHER_SHOT=<file.png>: saves the window after it has drawn (UI review
/// without screen capture); NHLLAUNCHER_TAB=<page> opens on that page.
fn screenshot_hook(ui: &AppWindow) -> Option<slint::Timer> {
    let shot = std::env::var("NHLLAUNCHER_SHOT").ok()?;
    if let Ok(page) = std::env::var("NHLLAUNCHER_TAB") {
        let page = match page.as_str() {
            "Home" | "Online" => "Play".to_string(),
            "Stats" => "Profile".to_string(),
            "Friends" => {
                ui.global::<LauncherState>().set_friends_open(true);
                "Play".to_string()
            }
            other => other.to_string(),
        };
        ui.global::<LauncherState>().set_page(page.into());
    }
    let weak = ui.as_weak();
    let timer = slint::Timer::default();
    timer.start(slint::TimerMode::SingleShot, Duration::from_millis(1500), move || {
        let Some(ui) = weak.upgrade() else { return };
        if let Ok(buffer) = ui.window().take_snapshot() {
            if let Err(e) = save_png(&shot, buffer.width(), buffer.height(), buffer.as_bytes()) {
                eprintln!("screenshot: {e}");
            }
        }
        if std::env::var_os("NHLLAUNCHER_QUIT_AFTER_SHOT").is_some() {
            let _ = slint::quit_event_loop();
        }
    });
    Some(timer)
}

fn save_png(path: &str, width: u32, height: u32, rgba: &[u8]) -> Result<(), String> {
    let file = std::fs::File::create(path).map_err(|e| e.to_string())?;
    let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), width, height);
    encoder.set_color(png::ColorType::Rgba);
    encoder.set_depth(png::BitDepth::Eight);
    let mut writer = encoder.write_header().map_err(|e| e.to_string())?;
    writer.write_image_data(rgba).map_err(|e| e.to_string())
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() == 4 && args[1] == "--apply-roster-pack" {
        std::process::exit(apply_roster_pack(&args[2], &args[3]));
    }
    let exe_dir = paths::exe_dir();

    // The launcher under its old name, updated: RinkSide.exe (which the same
    // update brought) takes over and removes this one.
    let self_name = paths::self_path().file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
    let renamed = exe_dir.join(paths::launcher_name());
    if self_name == updater::LEGACY_LAUNCHER && renamed.is_file() && launch::start_detached(&renamed).is_ok() {
        return;
    }

    // First run: a release's server.txt names the community server.
    let first_run = !Config::exists();
    let mut cfg = Config::load();
    if first_run {
        if let Ok(text) = std::fs::read_to_string(exe_dir.join("server.txt")) {
            if let Some(server) = text.lines().next().map(str::trim).filter(|s| !s.is_empty()) {
                cfg.server = server.to_string();
            }
        }
    }

    // The launcher a self-update replaced may still be closing for a moment.
    {
        let dir = exe_dir.clone();
        std::thread::spawn(move || {
            for _ in 0..10 {
                updater::clean_old_files(&dir);
                std::thread::sleep(Duration::from_secs(1));
            }
        });
    }

    let auto_update = cfg.auto_update;
    let app = Rc::new(RefCell::new(app::App::new(cfg, exe_dir)));
    if auto_update {
        app.borrow_mut().start_update();
    }
    app.borrow_mut().start_art_sync();
    app.borrow_mut().sync_rosters_now();

    let ui = match AppWindow::new() {
        Ok(ui) => ui,
        Err(e) => {
            rfd::MessageDialog::new()
                .set_title("RinkSide")
                .set_description(format!("RinkSide couldn't open its window: {e}"))
                .set_level(rfd::MessageLevel::Error)
                .show();
            std::process::exit(1);
        }
    };
    let _chrome = chrome::wire_chrome!(ui, WindowChrome);
    // Some Linux window managers ignore the preferred size of a frameless
    // window: ask for it once the window is up.
    let sizer = slint::Timer::default();
    {
        let weak = ui.as_weak();
        sizer.start(slint::TimerMode::SingleShot, Duration::from_millis(50), move || {
            if let Some(ui) = weak.upgrade() {
                ui.window().set_size(slint::LogicalSize::new(1200.0, 740.0));
            }
        });
    }
    let _tick = app::attach(&ui, Rc::clone(&app));
    let _shot = screenshot_hook(&ui);
    let _ = ui.run();
}

#[cfg(test)]
mod ui_tests {
    use super::*;
    use i_slint_backend_testing::ElementHandle;
    use slint::platform::PointerEventButton;
    use std::cell::RefCell;
    use std::rc::Rc;

    #[test]
    fn art_checkbox_unticks_and_ticks() {
        i_slint_backend_testing::init_no_event_loop();
        let ui = AppWindow::new().unwrap();
        // Tall enough that the Rosters section is on screen without scrolling.
        ui.window().set_size(slint::LogicalSize::new(1200.0, 2400.0));
        ui.show().unwrap();
        let state = ui.global::<LauncherState>();
        state.set_installed(true);
        state.set_latest_art(true);
        state.set_page("Install".into());
        let calls = Rc::new(RefCell::new(Vec::new()));
        {
            let (calls, weak) = (Rc::clone(&calls), ui.as_weak());
            state.on_set_latest_art(move |on| {
                calls.borrow_mut().push(on);
                weak.unwrap().global::<LauncherState>().set_latest_art(on);
            });
        }
        let boxes: Vec<_> = ElementHandle::find_by_element_type_name(&ui, "Checkbox").collect();
        // The two roster choices, then the pictures and uniforms box.
        assert_eq!(boxes.len(), 3);
        boxes[2].mock_single_click(PointerEventButton::Left);
        boxes[2].mock_single_click(PointerEventButton::Left);
        assert_eq!(*calls.borrow(), vec![false, true]);
    }

    #[test]
    fn art_checkbox_works_after_scrolling() {
        i_slint_backend_testing::init_no_event_loop();
        let ui = AppWindow::new().unwrap();
        ui.window().set_size(slint::LogicalSize::new(1200.0, 740.0));
        ui.show().unwrap();
        let state = ui.global::<LauncherState>();
        state.set_installed(true);
        state.set_latest_art(true);
        state.set_page("Install".into());
        let calls = Rc::new(RefCell::new(Vec::new()));
        {
            let (calls, weak) = (Rc::clone(&calls), ui.as_weak());
            state.on_set_latest_art(move |on| {
                calls.borrow_mut().push(on);
                weak.unwrap().global::<LauncherState>().set_latest_art(on);
            });
        }
        // Scroll the page to the bottom with the wheel.
        let position = slint::LogicalPosition::new(400.0, 400.0);
        for _ in 0..20 {
            ui.window().dispatch_event(slint::platform::WindowEvent::PointerScrolled { position, delta_x: 0.0, delta_y: -200.0 });
            i_slint_backend_testing::mock_elapsed_time(std::time::Duration::from_millis(300));
        }
        let boxes: Vec<_> = ElementHandle::find_by_element_type_name(&ui, "Checkbox").collect();
        let art = &boxes[2];
        let (p, size) = (art.absolute_position(), art.size());
        eprintln!("art checkbox at {p:?} size {size:?}");
        assert!(p.y >= 56.0 && p.y + size.height <= 740.0, "not on screen after scrolling");
        art.mock_single_click(PointerEventButton::Left);
        assert_eq!(*calls.borrow(), vec![false]);
    }
}
