// SPDX-License-Identifier: GPL-2.0-or-later
//! Multi-game integration manager (CS2 GSI, Dota 2 GSI, League of Legends Live Client Data, G HUB).

pub mod cs2_gsi;
pub mod dota2_gsi;
pub mod ghub;
pub mod lol_live;

use std::io::Read;
use std::path::PathBuf;
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

use crate::config::AppConfig;
use crate::hid_actor::{ConnectionState, HidCommand, HidHandle};
use crate::platform::detect_steam_roots;
use crate::visualizations::{VisualizationEngine, VizPriority};

use cs2_gsi::{Cs2GsiTracker, CS2_GSI_CFG_TEMPLATE};
use dota2_gsi::{Dota2GsiTracker, DOTA2_GSI_CFG_TEMPLATE};
use lol_live::LolLiveTracker;

pub fn parse_steam_library_vdf(vdf: &str) -> Vec<PathBuf> {
    let mut libs = Vec::new();
    for line in vdf.lines() {
        let parts: Vec<&str> = line.trim().split('"').collect();
        // Scan quoted tokens (odd indices) for "path" followed by the next quoted value
        let mut i = 1usize;
        while i + 2 < parts.len() {
            if parts[i].eq_ignore_ascii_case("path") {
                let val = parts[i + 2];
                if !val.is_empty() {
                    libs.push(PathBuf::from(val.replace("\\\\", "\\")));
                }
                break;
            }
            i += 2;
        }
    }
    libs
}

fn all_steam_libraries() -> Vec<PathBuf> {
    let mut out = Vec::new();
    for root in detect_steam_roots() {
        if !out.contains(&root) {
            out.push(root.clone());
        }
        let vdf = root.join("steamapps/libraryfolders.vdf");
        if let Ok(text) = std::fs::read_to_string(&vdf) {
            for lib in parse_steam_library_vdf(&text) {
                if !out.contains(&lib) {
                    out.push(lib);
                }
            }
        }
    }
    out
}

pub fn install_cs2_gsi_cfg(port: u16) -> Result<PathBuf, String> {
    for lib in all_steam_libraries() {
        let cfg_dir = lib.join("steamapps/common/Counter-Strike Global Offensive/game/csgo/cfg");
        if cfg_dir.exists() {
            let dst = cfg_dir.join("gamestate_integration_terranova.cfg");
            let content = CS2_GSI_CFG_TEMPLATE.replace("PORT_PLACEHOLDER", &port.to_string());
            std::fs::write(&dst, content).map_err(|e| format!("Failed writing CS2 GSI cfg: {e}"))?;
            return Ok(dst);
        }
    }
    Err("Counter-Strike 2 cfg directory not found in detected Steam libraries. Copy host/gamestate_integration_terranova.cfg manually into csgo/cfg/.".into())
}

pub fn install_dota2_gsi_cfg(port: u16) -> Result<PathBuf, String> {
    for lib in all_steam_libraries() {
        let base = lib.join("steamapps/common/dota 2 beta/game/dota/cfg");
        if base.exists() {
            let gsi_dir = base.join("gamestate_integration");
            std::fs::create_dir_all(&gsi_dir)
                .map_err(|e| format!("Failed creating Dota 2 GSI directory: {e}"))?;
            let dst = gsi_dir.join("gamestate_integration_terranova.cfg");
            let content = DOTA2_GSI_CFG_TEMPLATE.replace("PORT_PLACEHOLDER", &port.to_string());
            std::fs::write(&dst, content)
                .map_err(|e| format!("Failed writing Dota 2 GSI cfg: {e}"))?;
            return Ok(dst);
        }
    }
    Err("Dota 2 cfg directory not found in detected Steam libraries.".into())
}

pub struct GameBridgeManager {
    stop: Arc<AtomicBool>,
    dormant: Arc<AtomicBool>,
    lol_focused: Arc<AtomicBool>,
    cfg: Arc<Mutex<AppConfig>>,
    threads: Mutex<Vec<JoinHandle<()>>>,
}

impl GameBridgeManager {
    pub fn new(hid: HidHandle, viz: Arc<VisualizationEngine>, cfg: Arc<Mutex<AppConfig>>) -> Self {
        let stop = Arc::new(AtomicBool::new(false));
        let dormant = Arc::new(AtomicBool::new(
            hid.connection_state() != ConnectionState::Active,
        ));
        let lol_focused = Arc::new(AtomicBool::new(false));

        let mut threads = Vec::new();
        let (cs2_port, dota_port) = cfg
            .lock()
            .map(|c| (c.cs2_gsi_port, c.dota2_gsi_port))
            .unwrap_or((59873, 59874));

        // 1. CS2 GSI HTTP listener (zero-CPU blocking accept with 300ms timeout)
        if cs2_port > 0 {
            let (s, d, h, v, c) = (
                stop.clone(),
                dormant.clone(),
                hid.clone(),
                viz.clone(),
                cfg.clone(),
            );
            if let Ok(jh) = thread::Builder::new()
                .name("tn-cs2-gsi".into())
                .spawn(move || cs2_gsi_loop(cs2_port, s, d, h, v, c))
            {
                threads.push(jh);
            }
        }

        // 2. Dota 2 GSI HTTP listener
        if dota_port > 0 {
            let (s, d, h, v, c) = (
                stop.clone(),
                dormant.clone(),
                hid.clone(),
                viz.clone(),
                cfg.clone(),
            );
            if let Ok(jh) = thread::Builder::new()
                .name("tn-dota2-gsi".into())
                .spawn(move || dota2_gsi_loop(dota_port, s, d, h, v, c))
            {
                threads.push(jh);
            }
        }

        // 3. League of Legends Live Client Data poller (sleeps completely unless LoL focused & not dormant)
        {
            let (s, d, lf, v, c) = (
                stop.clone(),
                dormant.clone(),
                lol_focused.clone(),
                viz.clone(),
                cfg.clone(),
            );
            if let Ok(jh) = thread::Builder::new()
                .name("tn-lol-live".into())
                .spawn(move || lol_live_loop(s, d, lf, v, c))
            {
                threads.push(jh);
            }
        }

        Self {
            stop,
            dormant,
            lol_focused,
            cfg,
            threads: Mutex::new(threads),
        }
    }

    pub fn set_dormant(&self, dormant: bool) {
        self.dormant.store(dormant, Ordering::SeqCst);
    }

    pub fn on_foreground_app(&self, app: Option<&str>) {
        let is_lol = app
            .map(|a| {
                let l = a.to_ascii_lowercase();
                l.contains("league of legends") || l.contains("leagueclient")
            })
            .unwrap_or(false);
        self.lol_focused.store(is_lol, Ordering::SeqCst);
    }

    pub fn config(&self) -> AppConfig {
        self.cfg.lock().map(|g| g.clone()).unwrap_or_default()
    }

    pub fn shutdown(&self) {
        self.stop.store(true, Ordering::SeqCst);
        if let Ok(mut g) = self.threads.lock() {
            for jh in g.drain(..) {
                let _ = jh.join();
            }
        }
    }
}

fn cs2_gsi_loop(
    port: u16,
    stop: Arc<AtomicBool>,
    dormant: Arc<AtomicBool>,
    hid: HidHandle,
    viz: Arc<VisualizationEngine>,
    cfg: Arc<Mutex<AppConfig>>,
) {
    let srv = match tiny_http::Server::http(("127.0.0.1", port)) {
        Ok(s) => s,
        Err(_) => return,
    };
    let start = Instant::now();
    let mut tracker = Cs2GsiTracker::new(40.0);

    while !stop.load(Ordering::SeqCst) {
        match srv.recv_timeout(Duration::from_millis(300)) {
            Ok(Some(mut req)) => {
                let mut body = String::new();
                let _ = req.as_reader().take(64 * 1024).read_to_string(&mut body);
                let _ = req.respond(tiny_http::Response::from_string("ok"));

                if dormant.load(Ordering::SeqCst) || hid.is_safe_mode() {
                    continue;
                }
                let (enabled, mirror) = cfg
                    .lock()
                    .map(|c| (c.cs2_gsi_enabled, c.standard_mode_game_mirror))
                    .unwrap_or((true, true));
                if !enabled {
                    continue;
                }
                if let Ok(val) = serde_json::from_str::<serde_json::Value>(&body) {
                    let st = tracker.update(&val, start.elapsed().as_secs_f64());
                    let gaming = hid.latest_status().map(|s| s.gaming_mode).unwrap_or(false);
                    if gaming {
                        let _ = hid.send_command(HidCommand::SetTactical(st));
                    } else if mirror {
                        if let Some(osd) = tracker.standard_mode_osd(&st) {
                            let hold = if st.kill_pulse { 600 } else { 1100 };
                            viz.submit_osd(VizPriority::Event, osd, Duration::from_millis(hold));
                        }
                    }
                }
            }
            _ => {}
        }
    }
}

fn dota2_gsi_loop(
    port: u16,
    stop: Arc<AtomicBool>,
    dormant: Arc<AtomicBool>,
    hid: HidHandle,
    viz: Arc<VisualizationEngine>,
    cfg: Arc<Mutex<AppConfig>>,
) {
    let srv = match tiny_http::Server::http(("127.0.0.1", port)) {
        Ok(s) => s,
        Err(_) => return,
    };
    let mut tracker = Dota2GsiTracker::new();

    while !stop.load(Ordering::SeqCst) {
        match srv.recv_timeout(Duration::from_millis(300)) {
            Ok(Some(mut req)) => {
                let mut body = String::new();
                let _ = req.as_reader().take(64 * 1024).read_to_string(&mut body);
                let _ = req.respond(tiny_http::Response::from_string("ok"));

                if dormant.load(Ordering::SeqCst) || hid.is_safe_mode() {
                    continue;
                }
                let enabled = cfg.lock().map(|c| c.dota2_gsi_enabled).unwrap_or(false);
                if !enabled {
                    continue;
                }
                if let Ok(val) = serde_json::from_str::<serde_json::Value>(&body) {
                    if let Some(osd) = tracker.update(&val) {
                        viz.submit_osd(VizPriority::Event, osd, Duration::from_millis(800));
                    }
                }
            }
            _ => {}
        }
    }
}

fn lol_live_loop(
    stop: Arc<AtomicBool>,
    dormant: Arc<AtomicBool>,
    lol_focused: Arc<AtomicBool>,
    viz: Arc<VisualizationEngine>,
    cfg: Arc<Mutex<AppConfig>>,
) {
    let mut tracker = LolLiveTracker::new();
    while !stop.load(Ordering::SeqCst) {
        let enabled = cfg.lock().map(|c| c.lol_live_enabled).unwrap_or(false);
        if !enabled || dormant.load(Ordering::SeqCst) || !lol_focused.load(Ordering::SeqCst) {
            thread::sleep(Duration::from_millis(1500));
            continue;
        }
        // Riot's Live Client Data serves self-signed HTTPS strictly on loopback 127.0.0.1:2999.
        // Use system curl only when LoL is actively focused so we avoid pulling extra TLS verifier crates.
        if let Ok(out) = std::process::Command::new("curl")
            .args([
                "-sk",
                "--max-time",
                "1",
                "https://127.0.0.1:2999/liveclientdata/allgamedata",
            ])
            .output()
        {
            if out.status.success() {
                if let Ok(val) = serde_json::from_slice::<serde_json::Value>(&out.stdout) {
                    if let Some(osd) = tracker.update(&val) {
                        viz.submit_osd(VizPriority::Event, osd, Duration::from_millis(800));
                    }
                }
            }
        }
        thread::sleep(Duration::from_millis(650));
    }
}
