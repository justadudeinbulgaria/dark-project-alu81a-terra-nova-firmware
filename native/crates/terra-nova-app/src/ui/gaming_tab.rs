// SPDX-License-Identifier: GPL-2.0-or-later
//! Tab 3: Sparse Debounce, Game-Mode 3-Mode SOCD, Live CS2 Movement Trainer & Multi-Game Bridges.

use eframe::egui::{self, Color32, ProgressBar, RichText};
use serde_json::json;
use terra_nova_core::games::{install_cs2_gsi_cfg, install_dota2_gsi_cfg};
use terra_nova_core::protocol::socd_mode_name;

use crate::theme::*;
use crate::ui::{PolledState, TerraNovaUiApp};

pub fn render(app: &mut TerraNovaUiApp, ui: &mut egui::Ui, snap: &PolledState) {
    let st = snap.status_payload.status.as_ref();
    let gaming = st.map(|s| s.gaming_mode).unwrap_or(false);
    let safe_mode = st.map(|s| s.safe_mode).unwrap_or(false);
    let deb_mode = st.map(|s| s.debounce_mode).unwrap_or(0);
    let deb_ms = st.map(|s| s.debounce_ms).unwrap_or(5);
    let ad_m = st.map(|s| s.socd_ad_mode).unwrap_or(0);
    let ws_m = st.map(|s| s.socd_ws_mode).unwrap_or(0);
    let strict = st.map(|s| s.trainer_strict).unwrap_or(false);

    // 1. Debounce + Game-Mode SOCD
    ui.columns(2, |cols| {
        card_frame().show(&mut cols[0], |ui| {
            ui.label(RichText::new("Sparse Bitmask Debounce (Auto 5 ms Std / 3 ms Game)").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            if ui.radio(deb_mode == 0, "Asym Eager-Press / Defer-Release (g3ms Moonstone)").clicked() {
                app.post_async("Debounce Asym", "/api/v1/flags", json!({ "debounce_mode": 0 }));
            }
            if ui.radio(deb_mode == 1, "Sym Eager (0 ms press + 0 ms release lockout)").clicked() {
                app.post_async("Debounce Sym", "/api/v1/flags", json!({ "debounce_mode": 1 }));
            }
            ui.add_space(6.0);
            ui.horizontal(|ui| {
                ui.label("Window (Fn + V):");
                for ms in [3u8, 5, 8] {
                    let b = egui::Button::new(format!("{ms} ms"))
                        .fill(if deb_ms == ms { CYAN_DARK } else { Color32::from_rgb(30, 46, 73) });
                    if ui.add(b).clicked() {
                        app.post_async("Debounce Window", "/api/v1/flags", json!({ "debounce_ms": ms }));
                    }
                }
            });
        });

        card_frame().show(&mut cols[1], |ui| {
            ui.label(RichText::new("3-Mode Hardware SOCD (Game Mode Only)").strong().color(CYAN).size(14.0));
            ui.add_space(4.0);
            let note = if gaming {
                format!("Game Mode active — A+D={}, W+S={} (Fn+Z / Fn+X)", socd_mode_name(ad_m), socd_mode_name(ws_m))
            } else {
                "Permanently disabled in Standard Mode — flip the top-edge switch to Game Mode to configure.".into()
            };
            ui.label(RichText::new(note).size(12.0).color(if gaming { EMERALD } else { TEXT_MUTED }));
            ui.add_space(6.0);

            ui.add_enabled_ui(gaming && !safe_mode, |ui| {
                ui.horizontal(|ui| {
                    ui.label("A + D (Fn+Z):");
                    for (m, lbl) in [(0u8, "OFF"), (1, "Neutral (CS2)"), (2, "Last-Input")] {
                        let b = egui::Button::new(lbl)
                            .fill(if gaming && ad_m == m { CYAN_DARK } else { Color32::from_rgb(30, 46, 73) });
                        if ui.add(b).clicked() {
                            app.post_async("SOCD A+D", "/api/v1/flags", json!({ "socd_ad": m }));
                        }
                    }
                });
                ui.horizontal(|ui| {
                    ui.label("W + S (Fn+X):");
                    for (m, lbl) in [(0u8, "OFF"), (1, "Neutral"), (2, "Last-Input")] {
                        let b = egui::Button::new(lbl)
                            .fill(if gaming && ws_m == m { CYAN_DARK } else { Color32::from_rgb(30, 46, 73) });
                        if ui.add(b).clicked() {
                            app.post_async("SOCD W+S", "/api/v1/flags", json!({ "socd_ws": m }));
                        }
                    }
                });
            });
        });
    });

    ui.add_space(10.0);

    // 2. Live CS2 Movement Trainer Dashboard
    card_frame().show(ui, |ui| {
        ui.label(RichText::new("Live CS2 Movement Trainer Telemetry (Home arms · Home+End tactical)").strong().color(CYAN).size(14.0));
        ui.add_space(6.0);
        if let Some(mt) = &snap.trainer {
            let streak = st.map(|s| s.bhop_streak).unwrap_or(0);
            ui.horizontal(|ui| {
                ui.label(RichText::new(format!("Counter-Strafe: {}/{} ({:.1}%)  Overlaps={}  AvgGap={:.1}ms", mt.strafe_perf, mt.strafe_total, mt.strafe_perf_pct, mt.strafe_overlaps, mt.strafe_avg_gap_ms)).monospace().size(12.0));
                ui.add(ProgressBar::new((mt.strafe_perf_pct / 100.0).clamp(0.0, 1.0)).desired_width(140.0));
            });
            ui.horizontal(|ui| {
                ui.label(RichText::new(format!("Bhop Rhythm:    {}/{} ({:.1}%)  Streak={}  Best={}", mt.bhop_perf, mt.bhop_attempts, mt.bhop_perf_pct, streak, mt.bhop_best_streak)).monospace().size(12.0));
                ui.add(ProgressBar::new((mt.bhop_perf_pct / 100.0).clamp(0.0, 1.0)).desired_width(140.0));
            });
            ui.horizontal(|ui| {
                ui.label(RichText::new(format!("Crouch-Jump:    {}/{} ({:.1}%)   Jumpbug: {}/{}", mt.cj_perf, mt.cj_attempts, mt.cj_perf_pct, mt.jb_hits, mt.jb_attempts)).monospace().size(12.0));
                ui.add(ProgressBar::new((mt.cj_perf_pct / 100.0).clamp(0.0, 1.0)).desired_width(140.0));
            });
        } else {
            ui.label(RichText::new("Connect keyboard (unlocked from Safe Mode) to stream live trainer telemetry.").color(TEXT_MUTED));
        }
        ui.add_space(6.0);
        ui.horizontal(|ui| {
            let mut s_chk = strict;
            if ui.checkbox(&mut s_chk, "Strict Pro Mode (<= 8 ms vs <= 14/12 ms normal)").changed() {
                app.post_async("Trainer Strict", "/api/v1/flags", json!({ "trainer_strict": s_chk }));
            }
            if ui.button("Reset Session Stats").clicked() {
                app.post_async("Reset Trainer", "/api/v1/trainer/reset", json!({}));
            }
        });
    });

    ui.add_space(10.0);

    // 3. Multi-Game Integration Bridges + 1-Click Config Installers + CS2 Tactical Preview
    let mut cfg_changed = false;
    ui.columns(2, |cols| {
        card_frame().show(&mut cols[0], |ui| {
            ui.label(RichText::new("Game Integrations (CS2, Dota 2, League of Legends)").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            if ui.checkbox(&mut app.config.standard_mode_game_mirror, "Mirror Game Kill / C4 / Low-HP Events in Standard Mode (via 0x0D; SOCD stays OFF)").changed() {
                cfg_changed = true;
            }
            ui.separator();
            ui.horizontal(|ui| {
                if ui.checkbox(&mut app.config.cs2_gsi_enabled, format!("Counter-Strike 2 GSI (:{} )", app.config.cs2_gsi_port)).changed() {
                    cfg_changed = true;
                }
                if ui.button("1-Click Install CS2 Config").clicked() {
                    match install_cs2_gsi_cfg(app.config.cs2_gsi_port) {
                        Ok(p) => app.set_status(format!("Installed CS2 GSI config: {}", p.display())),
                        Err(e) => app.set_status(e),
                    }
                }
            });
            ui.horizontal(|ui| {
                if ui.checkbox(&mut app.config.dota2_gsi_enabled, format!("Dota 2 GSI (:{})", app.config.dota2_gsi_port)).changed() {
                    cfg_changed = true;
                }
                if ui.button("1-Click Install Dota 2 Config").clicked() {
                    match install_dota2_gsi_cfg(app.config.dota2_gsi_port) {
                        Ok(p) => app.set_status(format!("Installed Dota 2 GSI config: {}", p.display())),
                        Err(e) => app.set_status(e),
                    }
                }
            });
            if ui.checkbox(&mut app.config.lol_live_enabled, "League of Legends Live Client Data (127.0.0.1:2999, auto-sleeps when LoL unfocused)").changed() {
                cfg_changed = true;
            }
        });

        card_frame().show(&mut cols[1], |ui| {
            ui.label(RichText::new("CS2 Tactical HUD Preview (Game Mode)").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            ui.horizontal_wrapped(|ui| {
                ui.checkbox(&mut app.tac_preview.active, "Active");
                ui.add(egui::DragValue::new(&mut app.tac_preview.slot).range(0..=5).prefix("Slot "));
                ui.add(egui::DragValue::new(&mut app.tac_preview.c4_leds).range(0..=12).prefix("C4 "));
                ui.add(egui::DragValue::new(&mut app.tac_preview.hp_pct).range(0..=100).prefix("HP "));
                ui.add(egui::DragValue::new(&mut app.tac_preview.flash_lvl).range(0..=255).prefix("Flash "));
                ui.checkbox(&mut app.tac_preview.ammo_low, "Low Ammo");
                ui.checkbox(&mut app.tac_preview.defuse_kit, "Kit (5s)");
            });
            ui.add_space(6.0);
            ui.horizontal(|ui| {
                if ui.add(egui::Button::new("Apply Tactical").fill(CYAN_DARK)).clicked() {
                    let t = app.tac_preview;
                    app.post_async("Tactical Update", "/api/v1/tactical", json!({
                        "active": t.active, "slot": t.slot, "c4": t.c4_leds,
                        "ammo_low": t.ammo_low, "hp_pct": t.hp_pct, "flash_lvl": t.flash_lvl,
                        "defuse_kit": t.defuse_kit, "kill_pulse": false
                    }));
                }
                if ui.button("Test Kill Pulse").clicked() {
                    let t = app.tac_preview;
                    app.post_async("Kill Pulse", "/api/v1/tactical", json!({
                        "active": true, "slot": t.slot, "c4": t.c4_leds,
                        "ammo_low": t.ammo_low, "hp_pct": t.hp_pct, "flash_lvl": t.flash_lvl,
                        "defuse_kit": t.defuse_kit, "kill_pulse": true
                    }));
                }
                if ui.button("Clear").clicked() {
                    app.post_async("Clear Tactical", "/api/v1/tactical", json!({ "active": false }));
                }
            });
        });
    });

    if cfg_changed {
        app.push_config("Game Bridges Config");
    }
}
