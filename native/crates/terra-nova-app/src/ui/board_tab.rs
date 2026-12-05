// SPDX-License-Identifier: GPL-2.0-or-later
//! Tab 4: Interactive 81-Key ANSI 6x15 Visual Map (_FN Explorer, Switch Health Heatmap, Live Key/NKRO/SOCD Tester).

use std::collections::HashMap;
use std::time::Instant;

use eframe::egui::{self, Align2, Color32, FontId, RichText, Rounding, Stroke, Vec2};
use serde_json::json;
use terra_nova_core::protocol::{fn_shortcut_info, key_name, TERRA_NOVA_81_LAYOUT};

use crate::theme::*;
use crate::ui::{BoardMode, BoardUiState, PolledState, TerraNovaUiApp};

fn egui_key_to_label(k: egui::Key) -> Option<&'static str> {
    use egui::Key::*;
    Some(match k {
        Escape => "Esc", F1 => "F1", F2 => "F2", F3 => "F3", F4 => "F4", F5 => "F5", F6 => "F6",
        F7 => "F7", F8 => "F8", F9 => "F9", F10 => "F10", F11 => "F11", F12 => "F12", Delete => "Del",
        Backtick => "~", Num1 => "1", Num2 => "2", Num3 => "3", Num4 => "4", Num5 => "5",
        Num6 => "6", Num7 => "7", Num8 => "8", Num9 => "9", Num0 => "0", Minus => "-", Equals => "=",
        Backspace => "Bspc", Home => "Home",
        Tab => "Tab", Q => "Q", W => "W", E => "E", R => "R", T => "T", Y => "Y", U => "U",
        I => "I", O => "O", P => "P", OpenBracket => "[", CloseBracket => "]", Backslash => "\\", End => "End",
        A => "A", S => "S", D => "D", F => "F", G => "G", H => "H", J => "J", K => "K", L => "L",
        Semicolon => ";", Quote => "'", Enter => "Enter", PageUp => "PgUp",
        Z => "Z", X => "X", C => "C", V => "V", B => "B", N => "N", M => "M",
        Comma => ",", Period => ".", Slash => "/", ArrowUp => "Up", PageDown => "PgDn",
        Space => "Space", ArrowLeft => "Left", ArrowDown => "Down", ArrowRight => "Right",
        _ => return None,
    })
}

pub fn render(app: &mut TerraNovaUiApp, ui: &mut egui::Ui, snap: &PolledState) {
    let mut chatter_map: HashMap<(u8, u8), u8> = HashMap::new();
    if let Some(h) = &snap.health {
        for k in &h.top_keys {
            chatter_map.insert((k.row, k.col), k.count);
        }
    }

    // Live Key / NKRO / SOCD Tester input capture when in LiveTester mode
    if app.board.mode == BoardMode::LiveTester {
        ui.input(|i| {
            for ev in &i.events {
                if let egui::Event::Key { key, pressed, repeat, .. } = ev {
                    if let Some(lbl) = egui_key_to_label(*key) {
                        if *pressed {
                            if !*repeat {
                                let now = Instant::now();
                                if let Some(prev) = app.board.last_key_ts {
                                    let dt = now.duration_since(prev).as_secs_f32() * 1000.0;
                                    if dt > 0.2 && dt < 500.0 {
                                        app.board.min_interval_ms = Some(
                                            app.board.min_interval_ms.map(|m| m.min(dt)).unwrap_or(dt),
                                        );
                                        app.board.sum_interval_ms += dt;
                                        app.board.interval_count += 1;
                                    }
                                }
                                app.board.last_key_ts = Some(now);
                            }
                            app.board.held_labels.insert(lbl.to_string());
                            app.board.tested_labels.insert(lbl.to_string());
                            app.board.max_nkro = app.board.max_nkro.max(app.board.held_labels.len());
                        } else {
                            app.board.held_labels.remove(lbl);
                        }
                    }
                }
            }
        });
    }

    // 1. Visual 81-Key Keyboard Card
    card_frame().show(ui, |ui| {
        ui.horizontal_wrapped(|ui| {
            ui.label(RichText::new("Interactive 81-Key Terra Nova Visual Map (ANSI 6×15)").strong().color(CYAN).size(14.0));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                for (m, lbl) in [
                    (BoardMode::LiveTester, "Live Key / NKRO / SOCD Tester"),
                    (BoardMode::HealthHeatmap, "Switch Health Heatmap"),
                    (BoardMode::FnExplorer, "_FN Explorer"),
                ] {
                    if ui.selectable_label(app.board.mode == m, lbl).clicked() {
                        app.board.mode = m;
                    }
                }
            });
        });

        ui.add_space(8.0);
        let avail_w = ui.available_width().max(640.0);
        let board_h = (avail_w * (6.0 / 16.0)).clamp(210.0, 340.0);
        let (rect, resp) = ui.allocate_exact_size(Vec2::new(avail_w, board_h), egui::Sense::click_and_drag());
        let p = ui.painter();
        p.rect_filled(rect, Rounding::same(8.0), Color32::from_rgb(9, 16, 29));
        p.rect_stroke(rect, Rounding::same(8.0), Stroke::new(1.0_f32, BORDER));

        let pad = 8.0;
        let uw = (rect.width() - pad * 2.0) / 16.0;
        let uh = (rect.height() - pad * 2.0) / 6.0;
        let pointer = resp.hover_pos();

        for kd in TERRA_NOVA_81_LAYOUT {
            let kr = egui::Rect::from_min_size(
                egui::pos2(rect.left() + pad + kd.x * uw + 2.0, rect.top() + pad + kd.y * uh + 2.0),
                Vec2::new(kd.w * uw - 4.0, uh - 4.0),
            );
            let hovered = pointer.map(|pt| kr.contains(pt)).unwrap_or(false);
            if hovered {
                let cnt = chatter_map.get(&(kd.row, kd.col)).copied().unwrap_or(0);
                let fn_desc = fn_shortcut_info(kd.row, kd.col)
                    .map(|(_, d)| d)
                    .unwrap_or("No _FN binding (customizable in Vial)");
                app.board.inspect_text = format!(
                    "Key {} [{},{}]  ·  Chatter: {}  ·  {}",
                    kd.label, kd.row, kd.col, cnt, fn_desc
                );
            }

            let (mut fill, mut stroke_col, mut txt_col) = (
                Color32::from_rgb(20, 32, 54),
                Color32::from_rgb(43, 64, 100),
                Color32::from_rgb(203, 213, 225),
            );

            match app.board.mode {
                BoardMode::FnExplorer => {
                    if let Some((rgb, _)) = fn_shortcut_info(kd.row, kd.col) {
                        stroke_col = Color32::from_rgb(rgb[0], rgb[1], rgb[2]);
                        fill = Color32::from_rgba_unmultiplied(rgb[0], rgb[1], rgb[2], 42);
                        txt_col = Color32::WHITE;
                    }
                }
                BoardMode::HealthHeatmap => {
                    let cnt = chatter_map.get(&(kd.row, kd.col)).copied().unwrap_or(0);
                    if cnt >= 5 {
                        stroke_col = CRIMSON;
                        fill = Color32::from_rgba_unmultiplied(239, 68, 68, 120);
                        txt_col = Color32::WHITE;
                    } else if cnt > 0 {
                        stroke_col = AMBER;
                        fill = Color32::from_rgba_unmultiplied(245, 158, 11, 105);
                        txt_col = Color32::WHITE;
                    } else {
                        stroke_col = Color32::from_rgba_unmultiplied(16, 185, 129, 140);
                        fill = Color32::from_rgba_unmultiplied(16, 185, 129, 32);
                    }
                }
                BoardMode::LiveTester => {
                    if app.board.held_labels.contains(kd.label) {
                        fill = Color32::from_rgba_unmultiplied(56, 189, 248, 165);
                        stroke_col = Color32::from_rgb(125, 211, 252);
                        txt_col = Color32::WHITE;
                    } else if app.board.tested_labels.contains(kd.label) {
                        fill = Color32::from_rgba_unmultiplied(16, 185, 129, 80);
                        stroke_col = EMERALD;
                        txt_col = Color32::from_rgb(209, 250, 229);
                    }
                }
            }

            if hovered {
                stroke_col = CYAN;
                txt_col = Color32::WHITE;
            }
            p.rect_filled(kr, Rounding::same(5.0), fill);
            p.rect_stroke(kr, Rounding::same(5.0), Stroke::new(1.2_f32, stroke_col));
            p.text(
                kr.center(),
                Align2::CENTER_CENTER,
                kd.label,
                FontId::proportional(11.0),
                txt_col,
            );
        }

        ui.add_space(6.0);
        ui.label(RichText::new(&app.board.inspect_text).monospace().size(12.0).color(Color32::from_rgb(186, 230, 253)));

        if app.board.mode == BoardMode::LiveTester {
            ui.add_space(6.0);
            ui.horizontal_wrapped(|ui| {
                ui.label(RichText::new(format!("Held NKRO: {}", app.board.held_labels.len())).strong());
                ui.separator();
                ui.label(RichText::new(format!("Max NKRO: {}", app.board.max_nkro)).strong());
                ui.separator();
                ui.label(RichText::new(format!("Tested: {} / 81", app.board.tested_labels.len())).strong());
                ui.separator();
                if let Some(min_ms) = app.board.min_interval_ms {
                    let avg = app.board.sum_interval_ms / (app.board.interval_count.max(1) as f32);
                    ui.label(RichText::new(format!("Interval: min {min_ms:.1} ms · avg {avg:.1} ms")).monospace());
                } else {
                    ui.label(RichText::new("Interval: --").monospace());
                }
                ui.separator();
                ui.label("SOCD Live:");
                for k in ["A", "D", "W", "S"] {
                    let on = app.board.held_labels.contains(k);
                    egui::Frame::none()
                        .fill(if on { CYAN_DARK } else { BG_SURFACE })
                        .stroke(Stroke::new(1.0_f32, if on { CYAN } else { BORDER }))
                        .rounding(Rounding::same(4.0))
                        .inner_margin(egui::Margin::symmetric(6.0, 2.0))
                        .show(ui, |ui| {
                            ui.label(RichText::new(k).strong().color(if on { Color32::WHITE } else { TEXT_MUTED }));
                        });
                }
                if ui.button("Reset Tester").clicked() {
                    app.board = BoardUiState {
                        mode: BoardMode::LiveTester,
                        ..Default::default()
                    };
                }
            });
        }
    });

    ui.add_space(10.0);

    // 2. Per-Key Switch Health Monitor Table
    card_frame().show(ui, |ui| {
        ui.horizontal(|ui| {
            ui.label(RichText::new("Per-Key Mechanical Chatter Monitor (sub-25 ms re-trigger detector)").strong().color(CYAN).size(14.0));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui.button("Reset Counters").clicked() {
                    app.post_async("Reset Switch Health", "/api/v1/health/reset", json!({}));
                }
            });
        });
        ui.add_space(6.0);
        if let Some(h) = &snap.health {
            let clean = if h.total_chatter == 0 { " — All 81 switches clean!" } else { "" };
            ui.label(format!("Total detected sub-25 ms chatter events: {}{clean}", h.total_chatter));
            if !h.top_keys.is_empty() {
                ui.add_space(4.0);
                egui::Grid::new("health_grid").striped(true).show(ui, |ui| {
                    ui.label(RichText::new("Key").strong().color(CYAN));
                    ui.label(RichText::new("Matrix").strong().color(CYAN));
                    ui.label(RichText::new("Events").strong().color(CYAN));
                    ui.label(RichText::new("Assessment").strong().color(CYAN));
                    ui.end_row();
                    for k in &h.top_keys {
                        ui.label(key_name(k.row, k.col));
                        ui.label(RichText::new(format!("[{}, {}]", k.row, k.col)).monospace());
                        ui.label(RichText::new(k.count.to_string()).monospace());
                        ui.label(if k.count >= 5 { "Monitor / try 8 ms debounce" } else { "Occasional bounce" });
                        ui.end_row();
                    }
                });
            }
        } else {
            ui.label(RichText::new("Connect keyboard (unlocked from Safe Mode) to inspect switch health.").color(TEXT_MUTED));
        }
    });
}
