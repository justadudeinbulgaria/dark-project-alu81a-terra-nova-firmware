// SPDX-License-Identifier: GPL-2.0-or-later
//! Tab 1: Living Seascape Themes, 7-Swatch Custom Palette Editor (JSON shareable), RGB Alerts, App Layers.

use eframe::egui::{self, Color32, RichText, Rounding, Vec2};
use serde_json::json;
use terra_nova_core::protocol::{custom_theme_presets, CustomThemePalette};

use crate::theme::*;
use crate::ui::{PolledState, TerraNovaUiApp};

pub fn render(app: &mut TerraNovaUiApp, ui: &mut egui::Ui, snap: &PolledState) {
    let cur_theme = snap.status_payload.status.as_ref().map(|s| s.seascape_theme);
    let rain_on = snap
        .status_payload
        .status
        .as_ref()
        .map(|s| s.rain_enabled)
        .unwrap_or(false);

    // 1. Living Seascape Theme Selector
    card_frame().show(ui, |ui| {
        ui.label(RichText::new("Living Seascape Theme (RAM-only · 0 EEPROM wear · 350 ms cross-fade)").strong().color(CYAN).size(14.0));
        ui.add_space(6.0);
        ui.horizontal_wrapped(|ui| {
            for (tid, name, label) in [
                (0u8, "sunset", "Sunset (Golden Sun)"),
                (1u8, "night", "Moonlit Night (Aurora)"),
                (2u8, "dawn", "Sakura Dawn"),
                (3u8, "custom", "Custom Slot #4"),
            ] {
                let active = cur_theme == Some(tid);
                let btn = egui::Button::new(label)
                    .fill(if active { CYAN_DARK } else { Color32::from_rgb(30, 46, 73) });
                if ui.add(btn).clicked() {
                    app.post_async("Set Theme", "/api/v1/theme", json!({ "theme": name }));
                }
            }
            if ui.button("Auto by Local Time").clicked() {
                app.post_async("Auto Theme", "/api/v1/theme", json!({ "theme": "auto" }));
            }
            ui.separator();
            let mut r_chk = rain_on;
            if ui.checkbox(&mut r_chk, "Gentle Rain (Fn + R)").changed() {
                app.post_async("Toggle Rain", "/api/v1/flags", json!({ "rain": r_chk }));
            }
        });
    });

    ui.add_space(10.0);

    // 2. 7-Swatch Custom Seascape Theme Editor
    card_frame().show(ui, |ui| {
        ui.label(RichText::new("Custom Seascape Theme Editor (0xFC 0x0B · JSON compatible with Python & Web)").strong().color(CYAN).size(14.0));
        ui.add_space(6.0);
        let presets = custom_theme_presets();
        ui.horizontal_wrapped(|ui| {
            egui::ComboBox::from_id_salt("custom_preset_combo")
                .selected_text(presets[app.selected_preset.min(presets.len() - 1)].0)
                .show_ui(ui, |ui| {
                    for (idx, (name, _)) in presets.iter().enumerate() {
                        if ui.selectable_value(&mut app.selected_preset, idx, *name).clicked() {
                            app.config.custom_palette = presets[idx].1;
                        }
                    }
                });
            if ui.button("Load Preset").clicked() {
                app.config.custom_palette = presets[app.selected_preset.min(presets.len() - 1)].1;
            }
            if ui.add(egui::Button::new("Apply Live (RAM)").fill(CYAN_DARK)).clicked() {
                let pal = app.config.custom_palette;
                app.post_async(
                    "Custom Seascape Theme",
                    "/api/v1/custom-theme",
                    json!({ "apply_now": true, "palette": pal }),
                );
                app.push_config("Custom Palette");
            }
            if ui.button("Export .json").clicked() {
                if let Some(path) = rfd::FileDialog::new()
                    .set_file_name("terra_nova_theme.json")
                    .add_filter("JSON", &["json"])
                    .save_file()
                {
                    if let Ok(txt) = serde_json::to_string_pretty(&app.config.custom_palette) {
                        match std::fs::write(&path, txt) {
                            Ok(()) => app.set_status(format!("Exported {}", path.display())),
                            Err(e) => app.set_status(format!("Export error: {e}")),
                        }
                    }
                }
            }
            if ui.button("Import .json").clicked() {
                if let Some(path) = rfd::FileDialog::new()
                    .add_filter("JSON", &["json"])
                    .pick_file()
                {
                    match std::fs::read_to_string(&path)
                        .ok()
                        .and_then(|t| serde_json::from_str::<serde_json::Value>(&t).ok())
                        .and_then(|v| {
                            let target = v.get("palette").cloned().unwrap_or(v);
                            serde_json::from_value::<CustomThemePalette>(target).ok()
                        }) {
                        Some(pal) => {
                            app.config.custom_palette = pal;
                            app.post_async(
                                "Import Custom Theme",
                                "/api/v1/custom-theme",
                                json!({ "apply_now": true, "palette": pal }),
                            );
                            app.push_config("Custom Palette");
                        }
                        None => app.set_status("Invalid Custom Seascape JSON file."),
                    }
                }
            }
            if ui
                .checkbox(&mut app.config.reapply_custom_on_wake, "Re-apply on Reconnect")
                .changed()
            {
                app.push_config("Wake Re-apply");
            }
        });

        ui.add_space(6.0);
        // Live horizontal gradient preview bar
        let (rect, _) = ui.allocate_exact_size(Vec2::new(ui.available_width().max(200.0), 18.0), egui::Sense::hover());
        let p = ui.painter();
        let pal = app.config.custom_palette;
        let stops = [pal.sun, pal.sky_left, pal.sky_right, pal.cloud, pal.ocean_top, pal.glint, pal.ocean_deep];
        let seg_w = rect.width() / (stops.len() as f32);
        for (i, rgb) in stops.iter().enumerate() {
            let r = egui::Rect::from_min_size(
                egui::pos2(rect.left() + (i as f32) * seg_w, rect.top()),
                Vec2::new(seg_w + 0.5, rect.height()),
            );
            p.rect_filled(r, Rounding::ZERO, Color32::from_rgb(rgb[0], rgb[1], rgb[2]));
        }
        p.rect_stroke(rect, Rounding::same(4.0), egui::Stroke::new(1.0_f32, BORDER));

        ui.add_space(6.0);
        ui.horizontal_wrapped(|ui| {
            let mut swatch = |label: &str, rgb: &mut [u8; 3]| {
                ui.group(|ui| {
                    ui.horizontal(|ui| {
                        ui.label(label);
                        ui.color_edit_button_srgb(rgb);
                    });
                });
            };
            swatch("Sun", &mut app.config.custom_palette.sun);
            swatch("Sky L", &mut app.config.custom_palette.sky_left);
            swatch("Sky R", &mut app.config.custom_palette.sky_right);
            swatch("Cloud", &mut app.config.custom_palette.cloud);
            swatch("Ocean Top", &mut app.config.custom_palette.ocean_top);
            swatch("Ocean Deep", &mut app.config.custom_palette.ocean_deep);
            swatch("Glint", &mut app.config.custom_palette.glint);
        });
    });

    ui.add_space(10.0);

    // 3. Transient Top-Row RGB Alert + Per-App Profile Layers
    ui.columns(2, |cols| {
        card_frame().show(&mut cols[0], |ui| {
            ui.label(RichText::new("Transient Top-Row RGB Alert (0xFC 0x03)").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            ui.horizontal_wrapped(|ui| {
                for (name, rgb) in [
                    ("Cyan", [0u8, 220, 255]),
                    ("Emerald", [20, 255, 110]),
                    ("Gold", [255, 180, 20]),
                    ("Crimson", [255, 30, 30]),
                    ("Violet", [180, 70, 255]),
                    ("White", [255, 255, 255]),
                ] {
                    if ui.button(name).clicked() {
                        app.alert_rgb = rgb;
                    }
                }
            });
            ui.add_space(6.0);
            ui.horizontal(|ui| {
                ui.label("Color:");
                ui.color_edit_button_srgb(&mut app.alert_rgb);
                ui.label("Dur (0.1s):");
                ui.add(egui::DragValue::new(&mut app.alert_dur_100ms).range(1..=250));
                if ui.add(egui::Button::new("Send Alert").fill(CYAN_DARK)).clicked() {
                    let [r, g, b] = app.alert_rgb;
                    app.post_async(
                        "RGB Alert",
                        "/api/v1/alert",
                        json!({ "r": r, "g": g, "b": b, "dur_100ms": app.alert_dur_100ms }),
                    );
                }
                if ui.button("Clear").clicked() {
                    app.post_async("Clear Visuals", "/api/v1/clear", json!({}));
                }
            });
        });

        card_frame().show(&mut cols[1], |ui| {
            ui.label(RichText::new("Per-App Profile Layer (_USER0.._USER5)").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            ui.horizontal_wrapped(|ui| {
                if ui.button("Clear Layer").clicked() {
                    app.post_async("Clear App Layer", "/api/v1/layer", json!({ "layer": null }));
                }
                for l in 4u8..=9 {
                    if ui.button(format!("_USER{} (L{l})", l - 4)).clicked() {
                        app.post_async("Set App Layer", "/api/v1/layer", json!({ "layer": l }));
                    }
                }
            });
            ui.add_space(6.0);
            ui.horizontal_wrapped(|ui| {
                ui.label(RichText::new("Need full keymap/macro/tap-dance editing?").color(TEXT_MUTED).size(12.0));
                ui.hyperlink_to("Open vial.rocks", "https://vial.rocks");
            });
        });
    });
}
