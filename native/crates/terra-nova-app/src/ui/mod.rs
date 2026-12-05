// SPDX-License-Identifier: GPL-2.0-or-later
//! Ephemeral Kanagawa Deep Indigo egui Control Center (`terra-nova --ui`).
//! Talks to the headless daemon over 127.0.0.1:27182; closing the window exits this process
//! so 100% of GPU/font/canvas memory is reclaimed immediately.

mod api_tab;
mod board_tab;
mod flasher_tab;
mod gaming_tab;
mod visuals_tab;
mod viz_tab;

use std::collections::HashSet;
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::thread;
use std::time::{Duration, Instant};

use eframe::egui::{self, Color32, RichText, Rounding, Stroke, Vec2};
use serde_json::Value;
use terra_nova_core::api_server::ApiLogEntry;
use terra_nova_core::config::AppConfig;
use terra_nova_core::manifest::{FirmwareValidation, ReleaseEntry};
use terra_nova_core::platform::AudioSourceInfo;
use terra_nova_core::protocol::*;
use terra_nova_core::visualizations::audio_fft::FftSnapshot;

use crate::ipc_client::{DaemonIpcClient, DaemonStatusPayload};
use crate::theme::*;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ActiveTab {
    Visuals,
    Visualizations,
    Gaming,
    Board,
    Api,
    Flasher,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BoardMode {
    FnExplorer,
    HealthHeatmap,
    LiveTester,
}

#[derive(Default, Clone)]
pub struct PolledState {
    pub daemon_online: bool,
    pub status_payload: DaemonStatusPayload,
    pub trainer: Option<TrainerStats>,
    pub health: Option<SwitchHealthReport>,
    pub fft: FftSnapshot,
    pub audio_sources: Vec<AudioSourceInfo>,
    pub api_logs: Vec<ApiLogEntry>,
}

#[derive(Default)]
pub struct FlasherUiState {
    pub releases: Vec<ReleaseEntry>,
    pub selected_idx: usize,
    pub manifest_status: String,
    pub fw_source: String,
    pub fw_bytes: Option<Vec<u8>>,
    pub fw_val: Option<FirmwareValidation>,
    pub fw_sha_verified: bool,
    pub dfu_chip_text: String,
    pub dfu_ready: bool,
    pub confirm_model: bool,
    pub busy: bool,
    pub progress: f32,
    pub logs: Vec<String>,
}

pub struct BoardUiState {
    pub mode: BoardMode,
    pub inspect_text: String,
    pub held_labels: HashSet<String>,
    pub tested_labels: HashSet<String>,
    pub max_nkro: usize,
    pub last_key_ts: Option<Instant>,
    pub min_interval_ms: Option<f32>,
    pub sum_interval_ms: f32,
    pub interval_count: u32,
}

impl Default for BoardUiState {
    fn default() -> Self {
        Self {
            mode: BoardMode::FnExplorer,
            inspect_text: "Hover or click any key to inspect its matrix [row, col], _FN shortcut, and chatter count.".into(),
            held_labels: HashSet::new(),
            tested_labels: HashSet::new(),
            max_nkro: 0,
            last_key_ts: None,
            min_interval_ms: None,
            sum_interval_ms: 0.0,
            interval_count: 0,
        }
    }
}

pub struct TerraNovaUiApp {
    pub tab: ActiveTab,
    pub ipc: DaemonIpcClient,
    pub config: AppConfig,
    pub polled: Arc<Mutex<PolledState>>,
    pub active_tab_shared: Arc<Mutex<ActiveTab>>,
    pub stop_flag: Arc<AtomicBool>,
    pub status_line: Arc<Mutex<String>>,

    // Visuals tab state
    pub selected_preset: usize,
    pub alert_rgb: [u8; 3],
    pub alert_dur_100ms: u8,

    // Visualizations tab state
    pub new_rule_app: String,
    pub new_rule_layer: u8,

    // Gaming tab tactical preview state
    pub tac_preview: TacticalState,

    // Board & Flasher state
    pub board: BoardUiState,
    pub flasher: Arc<Mutex<FlasherUiState>>,

    // Smoke test counter
    smoke_test: bool,
    frames_rendered: u32,
}

impl TerraNovaUiApp {
    pub fn new(smoke_test: bool) -> Self {
        let cfg_path = AppConfig::default_config_path();
        let mut cfg = AppConfig::load_or_default(&cfg_path);
        let ipc = DaemonIpcClient::from_config(&cfg);
        if let Ok(live_cfg) = ipc.get_config() {
            cfg = live_cfg;
        }

        let polled = Arc::new(Mutex::new(PolledState::default()));
        let active_tab_shared = Arc::new(Mutex::new(ActiveTab::Visuals));
        let stop_flag = Arc::new(AtomicBool::new(false));
        let status_line = Arc::new(Mutex::new("Ready.".to_string()));
        let flasher = Arc::new(Mutex::new(FlasherUiState {
            manifest_status: "Click 'Refresh Releases' or 'Choose .bin' to load firmware.".into(),
            dfu_chip_text: "DFU status: Not checked yet".into(),
            logs: vec!["Ready. Hold Fn + Backspace (1.5 s) on Terra Nova to enter WB32 ROM DFU (0x342D:0xDFA0).".into()],
            ..Default::default()
        }));

        // Background IPC poll thread so UI stays 60 FPS and never blocks on HTTP/HID
        {
            let ipc_c = ipc.clone();
            let polled_c = polled.clone();
            let tab_c = active_tab_shared.clone();
            let stop_c = stop_flag.clone();
            let _ = thread::Builder::new().name("tn-ui-poll".into()).spawn(move || {
                let mut got_info = false;
                while !stop_c.load(Ordering::SeqCst) {
                    ipc_c.heartbeat();
                    let cur_tab = tab_c.lock().map(|g| *g).unwrap_or(ActiveTab::Visuals);

                    if !got_info {
                        if let Ok(info) = ipc_c.get_info() {
                            if let Ok(mut p) = polled_c.lock() {
                                p.audio_sources = info.audio_sources;
                            }
                            got_info = true;
                        }
                    }

                    match ipc_c.get_status() {
                        Ok(st) => {
                            let fft = if cur_tab == ActiveTab::Visualizations {
                                ipc_c.get_fft().ok()
                            } else {
                                None
                            };
                            let trainer = if cur_tab == ActiveTab::Gaming && st.connected {
                                ipc_c.get_trainer().ok()
                            } else {
                                None
                            };
                            let health = if cur_tab == ActiveTab::Board && st.connected {
                                ipc_c.get_health().ok()
                            } else {
                                None
                            };
                            let logs = if cur_tab == ActiveTab::Api {
                                ipc_c.get_logs().ok()
                            } else {
                                None
                            };
                            if let Ok(mut p) = polled_c.lock() {
                                p.daemon_online = true;
                                p.status_payload = st;
                                if let Some(f) = fft {
                                    p.fft = f;
                                }
                                if let Some(t) = trainer {
                                    p.trainer = Some(t);
                                }
                                if let Some(h) = health {
                                    p.health = Some(h);
                                }
                                if let Some(l) = logs {
                                    p.api_logs = l;
                                }
                            }
                        }
                        Err(_) => {
                            if let Ok(mut p) = polled_c.lock() {
                                p.daemon_online = false;
                            }
                        }
                    }

                    let sleep_ms = if cur_tab == ActiveTab::Visualizations { 110 } else { 450 };
                    thread::sleep(Duration::from_millis(sleep_ms));
                }
            });
        }

        // Kick off non-blocking manifest fetch for Flasher Version Picker (skip network in smoke test)
        if !smoke_test {
            flasher_tab::spawn_fetch_manifest(flasher.clone());
        }

        Self {
            tab: ActiveTab::Visuals,
            ipc,
            config: cfg,
            polled,
            active_tab_shared,
            stop_flag,
            status_line,
            selected_preset: 0,
            alert_rgb: [0, 210, 255],
            alert_dur_100ms: 15,
            new_rule_app: String::new(),
            new_rule_layer: 4,
            tac_preview: TacticalState {
                active: true,
                slot: 1,
                c4_leds: 0,
                ammo_low: false,
                hp_pct: 100,
                flash_lvl: 0,
                defuse_kit: false,
                kill_pulse: false,
            },
            board: BoardUiState::default(),
            flasher,
            smoke_test,
            frames_rendered: 0,
        }
    }

    pub fn set_status(&self, msg: impl Into<String>) {
        if let Ok(mut g) = self.status_line.lock() {
            *g = msg.into();
        }
    }

    pub fn post_async(&self, label: &'static str, path: &'static str, body: Value) {
        let ipc = self.ipc.clone();
        let sl = self.status_line.clone();
        let _ = thread::spawn(move || {
            let msg = match ipc.post_json(path, body) {
                Ok(_) => format!("{label}: OK"),
                Err(e) => format!("{label}: {e}"),
            };
            if let Ok(mut g) = sl.lock() {
                *g = msg;
            }
        });
    }

    pub fn push_config(&self, label: &'static str) {
        let ipc = self.ipc.clone();
        let cfg = self.config.clone();
        let sl = self.status_line.clone();
        let _ = thread::spawn(move || {
            let msg = match ipc.save_config(&cfg) {
                Ok(_) => format!("{label}: saved"),
                Err(e) => {
                    let _ = cfg.save(&AppConfig::default_config_path());
                    format!("{label}: saved locally (daemon offline: {e})")
                }
            };
            if let Ok(mut g) = sl.lock() {
                *g = msg;
            }
        });
    }
}

impl Drop for TerraNovaUiApp {
    fn drop(&mut self) {
        self.stop_flag.store(true, Ordering::SeqCst);
    }
}

impl eframe::App for TerraNovaUiApp {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        if self.smoke_test {
            self.frames_rendered += 1;
            if self.frames_rendered >= 4 {
                ctx.send_viewport_cmd(egui::ViewportCommand::Close);
            }
        }

        let refresh_ms = if self.tab == ActiveTab::Visualizations { 90 } else { 300 };
        ctx.request_repaint_after(Duration::from_millis(refresh_ms));

        let snap = self
            .polled
            .lock()
            .map(|g| g.clone())
            .unwrap_or_default();

        // Top chrome
        egui::TopBottomPanel::top("tn_top")
            .frame(egui::Frame::none().fill(BG_DEEP).inner_margin(egui::Margin::symmetric(14.0, 10.0)))
            .show(ctx, |ui| {
                // Hardware compatibility warning banner
                egui::Frame::none()
                    .fill(Color32::from_rgba_unmultiplied(120, 53, 15, 130))
                    .stroke(Stroke::new(1.0_f32, AMBER))
                    .rounding(Rounding::same(7.0))
                    .inner_margin(egui::Margin::symmetric(10.0, 6.0))
                    .show(ui, |ui| {
                        ui.label(
                            RichText::new(
                                "HARDWARE COMPATIBILITY: Exclusively for Dark Project ALU81A Terra Nova V1 (ANSI 81-key · WB32FQ95 · 0x342D:0xE40B / DFU 0xDFA0). Do NOT flash onto ISO or other models."
                            )
                            .color(Color32::from_rgb(253, 230, 138))
                            .size(12.0),
                        );
                    });

                ui.add_space(8.0);

                // Header row
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.label(
                            RichText::new("Terra Nova Native Control Center")
                                .size(19.0)
                                .strong()
                                .color(Color32::WHITE),
                        );
                        ui.label(
                            RichText::new("Dark Project ALU81A Terra Nova V1 · Native Rust · Deep Dormant Tray Daemon")
                                .size(11.5)
                                .color(TEXT_MUTED),
                        );
                    });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let (badge_txt, badge_bg, badge_stroke) = if !snap.daemon_online {
                            ("○ DAEMON OFFLINE".into(), Color32::from_rgb(59, 22, 34), CRIMSON)
                        } else if snap.status_payload.dfu_paused {
                            ("● DFU MODE PAUSED".into(), Color32::from_rgb(92, 46, 12), AMBER)
                        } else if snap.status_payload.dormant {
                            ("☾ DORMANT (NO KEYBOARD)".into(), Color32::from_rgb(30, 41, 59), TEXT_MUTED)
                        } else if let Some(st) = &snap.status_payload.status {
                            (
                                format!("● CONNECTED ({})", dev_name(st.transport_dev)),
                                Color32::from_rgb(6, 78, 59),
                                EMERALD,
                            )
                        } else {
                            ("● CONNECTED".into(), Color32::from_rgb(6, 78, 59), EMERALD)
                        };
                        egui::Frame::none()
                            .fill(badge_bg)
                            .stroke(Stroke::new(1.0_f32, badge_stroke))
                            .rounding(Rounding::same(6.0))
                            .inner_margin(egui::Margin::symmetric(10.0, 5.0))
                            .show(ui, |ui| {
                                ui.label(RichText::new(badge_txt).strong().size(12.0).color(Color32::WHITE));
                            });
                    });
                });

                // Safe Mode active banner
                if snap.status_payload.status.as_ref().map(|s| s.safe_mode).unwrap_or(false) {
                    ui.add_space(6.0);
                    egui::Frame::none()
                        .fill(Color32::from_rgb(6, 78, 59))
                        .stroke(Stroke::new(1.0_f32, EMERALD))
                        .rounding(Rounding::same(7.0))
                        .inner_margin(egui::Margin::symmetric(10.0, 6.0))
                        .show(ui, |ui| {
                            ui.label(
                                RichText::new("HARDWARE SAFE MODE ACTIVE (USB WRITES LOCKED) — Press Fn + S physically on the keyboard to unlock. Physical Fn + Backspace DFU flashing still works.")
                                    .strong()
                                    .color(Color32::from_rgb(167, 243, 208))
                                    .size(12.0),
                            );
                        });
                }

                ui.add_space(8.0);

                // 7 Telemetry Pills
                ui.horizontal_wrapped(|ui| {
                    let pill = |ui: &mut egui::Ui, text: String| {
                        egui::Frame::none()
                            .fill(BG_CARD)
                            .stroke(Stroke::new(1.0_f32, BORDER))
                            .rounding(Rounding::same(6.0))
                            .inner_margin(egui::Margin::symmetric(8.0, 4.0))
                            .show(ui, |ui| {
                                ui.label(RichText::new(text).size(11.5).strong());
                            });
                    };
                    if let Some(st) = &snap.status_payload.status {
                        let chg = if st.charging {
                            " ⚡"
                        } else if !st.usb_powered && st.battery_pct > 0 && st.battery_pct <= 25 {
                            " ECO"
                        } else {
                            ""
                        };
                        pill(ui, format!("Battery: {}%{}", st.battery_pct, chg));
                        pill(ui, format!("Mode: {}", if st.gaming_mode { "GAME" } else { "Standard" }));
                        pill(
                            ui,
                            format!(
                                "SOCD: A+D={} W+S={}",
                                socd_mode_name(st.socd_ad_mode),
                                socd_mode_name(st.socd_ws_mode)
                            ),
                        );
                        pill(
                            ui,
                            format!(
                                "Debounce: {} {}ms",
                                if st.debounce_mode == 0 { "Asym" } else { "Sym" },
                                st.debounce_ms
                            ),
                        );
                        pill(
                            ui,
                            format!(
                                "Seascape: {}{}",
                                theme_name(st.seascape_theme),
                                if st.rain_enabled { " +Rain" } else { "" }
                            ),
                        );
                        pill(ui, format!("WPM: {} (pk {})", st.wpm_live, st.wpm_peak));
                        pill(
                            ui,
                            format!(
                                "Layer: {} ({})",
                                st.active_layer,
                                if st.default_os != 0 { "Mac" } else { "Win" }
                            ),
                        );
                    } else {
                        for lbl in ["Battery: --", "Mode: --", "SOCD: --", "Debounce: --", "Seascape: --", "WPM: --", "Layer: --"] {
                            pill(ui, lbl.into());
                        }
                    }
                });

                ui.add_space(8.0);

                // 6-Tab Navigation Bar
                ui.horizontal_wrapped(|ui| {
                    for (t, title) in [
                        (ActiveTab::Visuals, "Seascape & Custom"),
                        (ActiveTab::Visualizations, "Native Visualizations"),
                        (ActiveTab::Gaming, "Gaming, SOCD & Games"),
                        (ActiveTab::Board, "81-Key Map, Tester & Health"),
                        (ActiveTab::Api, "Local API & G HUB"),
                        (ActiveTab::Flasher, "WB32 USB Flasher"),
                    ] {
                        let selected = self.tab == t;
                        if ui.selectable_label(selected, RichText::new(title).strong().size(13.0)).clicked() {
                            self.tab = t;
                            if let Ok(mut g) = self.active_tab_shared.lock() {
                                *g = t;
                            }
                        }
                    }
                });
            });

        // Bottom Status Bar
        egui::TopBottomPanel::bottom("tn_bottom")
            .frame(egui::Frame::none().fill(BG_SURFACE).inner_margin(egui::Margin::symmetric(14.0, 6.0)))
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    let s = self.status_line.lock().map(|g| g.clone()).unwrap_or_default();
                    ui.label(RichText::new(s).size(12.0).color(TEXT_MUTED));
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        ui.label(
                            RichText::new(format!(
                                "v{} · GPL-2.0-or-later · Closing window returns GPU RAM to OS (daemon stays in tray)",
                                env!("CARGO_PKG_VERSION")
                            ))
                            .size(11.0)
                            .color(TEXT_MUTED),
                        );
                    });
                });
            });

        // Main Panel
        egui::CentralPanel::default()
            .frame(egui::Frame::none().fill(BG_DEEP).inner_margin(egui::Margin::symmetric(14.0, 10.0)))
            .show(ctx, |ui| {
                egui::ScrollArea::vertical().auto_shrink([false; 2]).show(ui, |ui| {
                    match self.tab {
                        ActiveTab::Visuals => visuals_tab::render(self, ui, &snap),
                        ActiveTab::Visualizations => viz_tab::render(self, ui, &snap),
                        ActiveTab::Gaming => gaming_tab::render(self, ui, &snap),
                        ActiveTab::Board => board_tab::render(self, ui, &snap),
                        ActiveTab::Api => api_tab::render(self, ui, &snap),
                        ActiveTab::Flasher => flasher_tab::render(self, ui),
                    }
                });
            });
    }
}

pub fn run_ui(smoke_test: bool) -> i32 {
    let icon_rgba = make_icon_rgba(64, false);
    let viewport = egui::ViewportBuilder::default()
        .with_title("Terra Nova Native Control Center — ALU81A V1")
        .with_inner_size(Vec2::new(1040.0, 740.0))
        .with_min_inner_size(Vec2::new(820.0, 580.0))
        .with_icon(egui::IconData {
            rgba: icon_rgba,
            width: 64,
            height: 64,
        });

    let options = eframe::NativeOptions {
        viewport,
        ..Default::default()
    };

    let res = eframe::run_native(
        "Terra Nova Native Control Center",
        options,
        Box::new(move |cc| {
            apply_kanagawa_theme(&cc.egui_ctx);
            Ok(Box::new(TerraNovaUiApp::new(smoke_test)))
        }),
    );

    match res {
        Ok(()) => 0,
        Err(e) => {
            eprintln!("UI launch error: {e}");
            1
        }
    }
}


