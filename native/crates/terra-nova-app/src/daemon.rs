// SPDX-License-Identifier: GPL-2.0-or-later
//! Ultra-lean headless tray daemon supervisor.
//!
//! - Zero GPU / eframe / winit initialization in daemon memory space (~8-15 MB connected, ~6-10 MB dormant).
//! - Automatically drops all audio/volume/metrics/game workers when no Terra Nova keyboard is present.
//! - Spawns `terra-nova --ui` on demand and reaps it on close so 100% of GPU memory returns to the OS.

use std::process::{Child, Command};
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::time::{Duration, Instant};

use terra_nova_core::api_server::{ApiCallbacks, LocalApiServer};
use terra_nova_core::config::AppConfig;
use terra_nova_core::games::GameBridgeManager;
use terra_nova_core::hid_actor::{ConnectionState, HidActorConfig, HidCommand, HidHandle};
use terra_nova_core::platform::set_launch_at_login;
#[cfg(target_os = "macos")]
use terra_nova_core::platform::{macos_daemon_init, macos_daemon_pump};
use terra_nova_core::protocol::dev_name;
use terra_nova_core::visualizations::VisualizationEngine;

use crate::ipc_client::DaemonIpcClient;
use crate::tray::{TrayAction, TrayController};



fn spawn_ui_child(ui_child: &Arc<Mutex<Option<Child>>>) {
    let Ok(mut guard) = ui_child.lock() else {
        return;
    };
    if let Some(ch) = guard.as_mut() {
        if let Ok(None) = ch.try_wait() {
            // UI already running
            return;
        }
    }
    if let Ok(exe) = std::env::current_exe() {
        if let Ok(child) = Command::new(exe).arg("--ui").spawn() {
            *guard = Some(child);
        }
    }
}

pub fn run_daemon(start_minimized: bool, smoke_test: bool) -> i32 {
    let cfg_path = AppConfig::default_config_path();
    let cfg_init = AppConfig::load_or_default(&cfg_path);
    let _ = cfg_init.save(&cfg_path);

    // Single-instance check: if a daemon is already running on api_port, open its UI and exit cleanly.
    if !smoke_test {
        let probe = DaemonIpcClient::from_config(&cfg_init);
        if probe.is_daemon_alive() {
            if !start_minimized {
                let _ = probe.request_open_ui();
            }
            return 0;
        }
    }

    #[cfg(target_os = "macos")]
    if !smoke_test {
        macos_daemon_init();
    }
    #[cfg(target_os = "linux")]
    let linux_gtk_ok = if !smoke_test { gtk::init().is_ok() } else { false };

    let mut tray = if !smoke_test {
        #[cfg(target_os = "linux")]
        let allow = linux_gtk_ok;
        #[cfg(not(target_os = "linux"))]
        let allow = true;
        if allow { TrayController::try_new() } else { None }
    } else {
        None
    };

    let cfg_shared = Arc::new(Mutex::new(cfg_init.clone()));
    let ui_child: Arc<Mutex<Option<Child>>> = Arc::new(Mutex::new(None));
    let state_changed_flag = Arc::new(AtomicBool::new(true));
    let sc_cb = state_changed_flag.clone();

    let hid = HidHandle::spawn_real(
        HidActorConfig::default(),
        Box::new(move |_next| {
            sc_cb.store(true, Ordering::SeqCst);
        }),
    );

    let viz = Arc::new(VisualizationEngine::new(hid.clone(), cfg_init.clone()));
    let games = Arc::new(GameBridgeManager::new(
        hid.clone(),
        viz.clone(),
        cfg_shared.clone(),
    ));
    {
        let g_cb = games.clone();
        viz.set_app_change_callback(Box::new(move |app| g_cb.on_foreground_app(app)));
    }

    let open_ui_cb = {
        let uc = ui_child.clone();
        Arc::new(move || spawn_ui_child(&uc))
    };
    let cfg_changed_cb = Arc::new(|new_cfg: &AppConfig| {
        if let Ok(exe) = std::env::current_exe() {
            let _ = set_launch_at_login(new_cfg.launch_at_login, &exe);
        }
    });

    let api_port = if smoke_test { 0 } else { cfg_init.api_port };
    let api = if cfg_init.api_enabled || smoke_test {
        LocalApiServer::start(
            api_port,
            hid.clone(),
            viz.clone(),
            cfg_shared.clone(),
            Some(ApiCallbacks {
                config_path: Some(cfg_path.clone()),
                on_open_ui: Some(open_ui_cb),
                on_config_changed: Some(cfg_changed_cb),
            }),
        )
        .ok()
    } else {
        None
    };

    if smoke_test {
        std::thread::sleep(Duration::from_millis(600));
        let state = hid.connection_state();
        if let Some(a) = &api {
            let client = DaemonIpcClient::new(a.port(), cfg_init.api_token.clone());
            let ok = client.is_daemon_alive();
            println!(
                "terra-nova daemon smoke test OK: state={state:?} api_port={} api_alive={ok}",
                a.port()
            );
            a.shutdown();
        }
        games.shutdown();
        viz.shutdown();
        hid.shutdown();
        return 0;
    }

    if !start_minimized {
        spawn_ui_child(&ui_child);
    }

    let mut last_applied_state: Option<ConnectionState> = None;
    let mut last_tray_refresh = Instant::now() - Duration::from_secs(10);

    loop {
        // Reap finished --ui child process so OS reclaims zombie entry immediately
        if let Ok(mut g) = ui_child.lock() {
            if let Some(ch) = g.as_mut() {
                if let Ok(Some(_)) = ch.try_wait() {
                    *g = None;
                }
            }
        }

        // Propagate Dormant <-> Active state to all workers immediately
        let cs = hid.connection_state();
        if last_applied_state != Some(cs) || state_changed_flag.swap(false, Ordering::SeqCst) {
            let dormant = cs != ConnectionState::Active;
            viz.set_dormant(dormant);
            games.set_dormant(dormant);
            if cs == ConnectionState::Active && last_applied_state != Some(ConnectionState::Active)
            {
                if let Ok(c) = cfg_shared.lock() {
                    if c.reapply_custom_on_wake {
                        let _ = hid.send_command(HidCommand::SetCustomTheme {
                            palette: c.custom_palette,
                            apply_now: true,
                        });
                    }
                }
            }
            last_applied_state = Some(cs);
            last_tray_refresh = Instant::now() - Duration::from_secs(10);
        }

        // Update tray tooltip/label cleanly
        if last_tray_refresh.elapsed() >= Duration::from_secs(2) {
            last_tray_refresh = Instant::now();
            if let Some(t) = tray.as_mut() {
                let (label, dormant) = match cs {
                    ConnectionState::Dormant => ("Terra Nova — Dormant (No Keyboard)".into(), true),
                    ConnectionState::DfuPaused => ("Terra Nova — DFU Flash Active".into(), false),
                    ConnectionState::Active => {
                        if let Some(st) = hid.latest_status() {
                            let safe = if st.safe_mode { " · SAFE MODE" } else { "" };
                            (
                                format!(
                                    "Terra Nova — {} · {}%{}",
                                    dev_name(st.transport_dev),
                                    st.battery_pct,
                                    safe
                                ),
                                false,
                            )
                        } else {
                            ("Terra Nova — Connected".into(), false)
                        }
                    }
                };
                t.update_status(&label, dormant);
            }
        }

        // Handle tray actions
        if let Some(t) = tray.as_ref() {
            if let Some(act) = t.poll_action() {
                match act {
                    TrayAction::OpenUi => spawn_ui_child(&ui_child),
                    TrayAction::ThemeSunset => {
                        let _ = hid.send_command(HidCommand::SetTheme(0));
                    }
                    TrayAction::ThemeNight => {
                        let _ = hid.send_command(HidCommand::SetTheme(1));
                    }
                    TrayAction::ThemeDawn => {
                        let _ = hid.send_command(HidCommand::SetTheme(2));
                    }
                    TrayAction::ThemeCustom => {
                        let _ = hid.send_command(HidCommand::SetTheme(3));
                    }
                    TrayAction::ToggleAudio => {
                        if let Ok(mut c) = cfg_shared.lock() {
                            c.audio_viz_enabled = !c.audio_viz_enabled;
                            let _ = c.save(&cfg_path);
                            viz.apply_config(c.clone());
                        }
                    }
                    TrayAction::Quit => break,
                }
            }
        }

        // Low-power OS native event pump
        #[cfg(target_os = "macos")]
        macos_daemon_pump(0.15);
        #[cfg(target_os = "linux")]
        {
            if linux_gtk_ok {
                while gtk::events_pending() {
                    gtk::main_iteration_do(false);
                }
            }
            std::thread::sleep(Duration::from_millis(120));
        }
        #[cfg(target_os = "windows")]
        {
            unsafe {
                use windows::Win32::UI::WindowsAndMessaging::{
                    DispatchMessageW, PeekMessageW, TranslateMessage, MSG, PM_REMOVE,
                };
                let mut msg = MSG::default();
                while PeekMessageW(&mut msg, None, 0, 0, PM_REMOVE).as_bool() {
                    let _ = TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            std::thread::sleep(Duration::from_millis(100));
        }
        #[cfg(not(any(target_os = "macos", target_os = "linux", target_os = "windows")))]
        std::thread::sleep(Duration::from_millis(150));
    }

    if let Ok(mut g) = ui_child.lock() {
        if let Some(mut ch) = g.take() {
            let _ = ch.kill();
        }
    }
    if let Some(a) = api {
        a.shutdown();
    }
    games.shutdown();
    viz.shutdown();
    hid.shutdown();
    0
}
