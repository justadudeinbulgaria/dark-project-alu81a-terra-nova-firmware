// SPDX-License-Identifier: GPL-2.0-or-later
//! Tab 2: Standard-Mode Native Visualizations (Volume/Mute OSD, Audio FFT, CPU/RAM Meter, Media, Focus, Dormant).

use eframe::egui::{self, Color32, RichText, Rounding, Stroke, Vec2};
use serde_json::json;
use terra_nova_core::config::{AudioVizMode, MetricsKind};

use crate::theme::*;
use crate::ui::{PolledState, TerraNovaUiApp};

pub fn render(app: &mut TerraNovaUiApp, ui: &mut egui::Ui, snap: &PolledState) {
    let mut changed = false;

    // 1. Standard-Mode Volume / Mute Hardware OSD Bar
    card_frame().show(ui, |ui| {
        ui.label(RichText::new("System Volume & Mute Hardware OSD (Standard & Game Mode · 0xFC 0x0D)").strong().color(CYAN).size(14.0));
        ui.add_space(6.0);
        ui.horizontal_wrapped(|ui| {
            if ui
                .checkbox(
                    &mut app.config.volume_osd_enabled,
                    "Show live volume bar (1-0) & crimson mute pulse when system audio changes",
                )
                .changed()
            {
                changed = true;
            }
        });
        ui.add_space(6.0);
        ui.horizontal_wrapped(|ui| {
            ui.label(RichText::new("Test on keyboard:").color(TEXT_MUTED));
            if ui.button("65% Volume Bar").clicked() {
                app.post_async(
                    "Test Volume Bar",
                    "/api/v1/osd",
                    json!({ "style": "bar", "row": "numbers", "level": 65, "rgb": [24, 225, 165], "duration_ms": 1500, "trough": true, "fade": true }),
                );
            }
            if ui.button("Mute Pulse").clicked() {
                app.post_async(
                    "Test Mute Pulse",
                    "/api/v1/osd",
                    json!({ "style": "pulse", "row": "numbers", "level": 40, "rgb": [255, 45, 55], "duration_ms": 1500, "trough": true, "fade": true }),
                );
            }
            if ui.button("Edge Flash").clicked() {
                app.post_async(
                    "Test Edge Flash",
                    "/api/v1/osd",
                    json!({ "style": "edge_flash", "row": "edges", "level": 100, "rgb": [56, 215, 255], "duration_ms": 600 }),
                );
            }
            if ui.button("Clear OSD").clicked() {
                app.post_async("Clear OSD", "/api/v1/clear", json!({}));
            }
        });
    });

    ui.add_space(10.0);

    // 2. Native OS Audio-Reactive Engine (CoreAudio Process Tap / WASAPI Loopback / PipeWire)
    card_frame().show(ui, |ui| {
        ui.horizontal(|ui| {
            ui.label(RichText::new("Native Audio-Reactive Visualizer (0 Extra MCU RAM)").strong().color(CYAN).size(14.0));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                let note = format!(
                    "Energy {:3} · {}",
                    snap.fft.energy,
                    if snap.fft.status_note.is_empty() { "Idle" } else { &snap.fft.status_note }
                );
                ui.label(RichText::new(note).monospace().size(11.5).color(if snap.fft.beat { CYAN } else { TEXT_MUTED }));
            });
        });
        ui.add_space(6.0);

        ui.horizontal_wrapped(|ui| {
            if ui
                .checkbox(&mut app.config.audio_viz_enabled, "Enable Live Audio-Reactive Engine")
                .changed()
            {
                changed = true;
            }
            ui.separator();
            ui.label("Mode:");
            for (m, lbl) in [
                (AudioVizMode::SeascapeRipples, "Seascape Ripples (0x0C)"),
                (AudioVizMode::VuMeterFn, "F1-F12 VU Meter (0x0D)"),
                (AudioVizMode::VuMeterNumbers, "1-0 VU Meter (0x0D)"),
            ] {
                if ui.selectable_label(app.config.audio_viz_mode == m, lbl).clicked() {
                    app.config.audio_viz_mode = m;
                    changed = true;
                }
            }
        });

        ui.add_space(6.0);
        ui.horizontal_wrapped(|ui| {
            ui.label("Audio Source:");
            let cur_label = snap
                .audio_sources
                .iter()
                .find(|s| s.id == app.config.audio_source_id)
                .map(|s| s.name.as_str())
                .unwrap_or(&app.config.audio_source_id);
            egui::ComboBox::from_id_salt("audio_src_combo")
                .width(300.0)
                .selected_text(cur_label)
                .show_ui(ui, |ui| {
                    for src in &snap.audio_sources {
                        if ui
                            .selectable_value(&mut app.config.audio_source_id, src.id.clone(), &src.name)
                            .changed()
                        {
                            changed = true;
                        }
                    }
                });
            ui.label("Sensitivity:");
            if ui
                .add(egui::Slider::new(&mut app.config.audio_sensitivity, 0.5..=2.5).step_by(0.1))
                .changed()
            {
                changed = true;
            }
        });

        ui.add_space(6.0);
        // Live 32-band Kanagawa FFT visualizer canvas
        let (rect, _) = ui.allocate_exact_size(Vec2::new(ui.available_width().max(240.0), 74.0), egui::Sense::hover());
        let p = ui.painter();
        p.rect_filled(rect, Rounding::same(6.0), Color32::from_rgb(9, 16, 29));
        p.rect_stroke(rect, Rounding::same(6.0), Stroke::new(1.0_f32, BORDER));
        let bar_w = rect.width() / 32.0;
        for (i, &val) in snap.fft.bands.iter().enumerate() {
            let bh = ((val as f32 / 255.0) * (rect.height() - 8.0)).max(2.0);
            let bx = rect.left() + (i as f32) * bar_w + 2.0;
            let bar_rect = egui::Rect::from_min_max(
                egui::pos2(bx, rect.bottom() - bh - 3.0),
                egui::pos2((bx + bar_w - 4.0).max(bx + 2.0), rect.bottom() - 3.0),
            );
            let col = if i < 4 {
                if snap.fft.beat { Color32::from_rgb(125, 211, 252) } else { CYAN }
            } else {
                EMERALD
            };
            p.rect_filled(bar_rect, Rounding::same(2.0), col);
        }
        if cfg!(target_os = "macos") {
            ui.add_space(4.0);
            ui.label(
                RichText::new("macOS note: System Audio uses CoreAudio Process Taps (macOS 14.2+, zero virtual driver). Ad-hoc builds may ask to re-grant 'System Audio Recording' after app updates; BlackHole/Mic inputs work anytime.")
                    .size(11.0)
                    .color(TEXT_MUTED),
            );
        }
    });

    ui.add_space(10.0);

    // 3. Ambient Metrics, Media, Focus & Low-Power Background Settings
    ui.columns(2, |cols| {
        card_frame().show(&mut cols[0], |ui| {
            ui.label(RichText::new("Ambient Meters, Media & Power").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            if ui.checkbox(&mut app.config.metrics_bar_enabled, "Show System Load Meter on F1-F12 (yields to Volume/Game)").changed() {
                changed = true;
            }
            ui.horizontal(|ui| {
                ui.label("Metric:");
                if ui.radio_value(&mut app.config.metrics_kind, MetricsKind::Cpu, "CPU %").changed() {
                    changed = true;
                }
                if ui.radio_value(&mut app.config.metrics_kind, MetricsKind::Ram, "RAM %").changed() {
                    changed = true;
                }
            });
            ui.add_space(4.0);
            let media_lbl = if cfg!(target_os = "macos") {
                "Media Track-Change Edge Flash (API-driven on macOS)"
            } else {
                "OS Media Track-Change Edge Flash (SMTC / MPRIS2)"
            };
            if ui.checkbox(&mut app.config.media_osd_enabled, media_lbl).changed() {
                changed = true;
            }
            if ui.checkbox(&mut app.config.focus_flash_enabled, "Subtle Edge Flash when App Profile Layer switches").changed() {
                changed = true;
            }
            if ui.checkbox(&mut app.config.auto_time_theme, "Auto-Switch Seascape Theme by Local Time").changed() {
                changed = true;
            }
            ui.separator();
            if ui.checkbox(&mut app.config.launch_at_login, "Launch Silent Tray Daemon at Login (--minimized)").changed() {
                changed = true;
            }
            ui.label(
                RichText::new("Deep Dormant Mode: Automatically tears down all audio/volume/metrics/game workers whenever keyboard is unplugged (~0.0% CPU, ~6-10 MB RAM).")
                    .size(11.0)
                    .color(EMERALD),
            );
        });

        card_frame().show(&mut cols[1], |ui| {
            ui.label(RichText::new("Foreground App -> Layer Auto-Switch Rules").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            let mut to_remove: Option<String> = None;
            for (app_name, layer) in &app.config.app_layers {
                ui.horizontal(|ui| {
                    ui.label(RichText::new(format!("{app_name}  ->  _USER{} (L{layer})", layer.saturating_sub(4))).monospace().size(12.0));
                    if ui.small_button("×").clicked() {
                        to_remove = Some(app_name.clone());
                    }
                });
            }
            if let Some(k) = to_remove {
                app.config.app_layers.remove(&k);
                changed = true;
            }
            ui.add_space(6.0);
            ui.horizontal(|ui| {
                ui.add(egui::TextEdit::singleline(&mut app.new_rule_app).hint_text("e.g. code.exe / Blender").desired_width(150.0));
                ui.add(egui::DragValue::new(&mut app.new_rule_layer).range(4..=9).prefix("L"));
                if ui.button("Add").clicked() && !app.new_rule_app.trim().is_empty() {
                    app.config.app_layers.insert(app.new_rule_app.trim().to_string(), app.new_rule_layer);
                    app.new_rule_app.clear();
                    changed = true;
                }
            });
        });
    });

    if changed {
        app.push_config("Visualizations Config");
    }
}
