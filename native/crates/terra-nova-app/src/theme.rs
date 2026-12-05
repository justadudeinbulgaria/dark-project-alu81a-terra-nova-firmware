// SPDX-License-Identifier: GPL-2.0-or-later
//! Kanagawa Deep Indigo theme & procedural RGBA icon generator for tray and window chrome.

use eframe::egui::{self, Color32, Rounding, Stroke, Visuals};

pub const BG_DEEP: Color32 = Color32::from_rgb(11, 17, 32);
pub const BG_SURFACE: Color32 = Color32::from_rgb(17, 26, 46);
pub const BG_CARD: Color32 = Color32::from_rgb(22, 34, 56);
pub const BORDER: Color32 = Color32::from_rgb(37, 56, 88);
pub const TEXT_MAIN: Color32 = Color32::from_rgb(232, 238, 248);
pub const TEXT_MUTED: Color32 = Color32::from_rgb(146, 166, 197);
pub const CYAN: Color32 = Color32::from_rgb(56, 189, 248);
pub const CYAN_DARK: Color32 = Color32::from_rgb(2, 132, 199);
pub const EMERALD: Color32 = Color32::from_rgb(16, 185, 129);
pub const AMBER: Color32 = Color32::from_rgb(245, 158, 11);
pub const CRIMSON: Color32 = Color32::from_rgb(239, 68, 68);

pub fn apply_kanagawa_theme(ctx: &egui::Context) {
    let mut visuals = Visuals::dark();
    visuals.window_fill = BG_DEEP;
    visuals.panel_fill = BG_DEEP;
    visuals.extreme_bg_color = Color32::from_rgb(9, 16, 29);
    visuals.faint_bg_color = BG_SURFACE;
    visuals.widgets.noninteractive.bg_fill = BG_CARD;
    visuals.widgets.noninteractive.bg_stroke = Stroke::new(1.0_f32, BORDER);
    visuals.widgets.noninteractive.fg_stroke = Stroke::new(1.0_f32, TEXT_MAIN);
    visuals.widgets.inactive.bg_fill = Color32::from_rgb(30, 46, 73);
    visuals.widgets.inactive.bg_stroke = Stroke::new(1.0_f32, Color32::from_rgb(48, 71, 108));
    visuals.widgets.inactive.fg_stroke = Stroke::new(1.0_f32, TEXT_MAIN);
    visuals.widgets.inactive.rounding = Rounding::same(6.0);
    visuals.widgets.hovered.bg_fill = Color32::from_rgb(40, 63, 99);
    visuals.widgets.hovered.bg_stroke = Stroke::new(1.0_f32, CYAN);
    visuals.widgets.hovered.rounding = Rounding::same(6.0);
    visuals.widgets.active.bg_fill = CYAN_DARK;
    visuals.widgets.active.bg_stroke = Stroke::new(1.0_f32, CYAN);
    visuals.widgets.active.rounding = Rounding::same(6.0);
    visuals.selection.bg_fill = Color32::from_rgb(12, 74, 110);
    visuals.selection.stroke = Stroke::new(1.0_f32, CYAN);
    ctx.set_visuals(visuals);
}

pub fn card_frame() -> egui::Frame {
    egui::Frame::none()
        .fill(BG_CARD)
        .stroke(Stroke::new(1.0_f32, BORDER))
        .rounding(Rounding::same(9.0))
        .inner_margin(egui::Margin::same(12.0))
}

/// Generates a crisp circular Kanagawa Seascape (Golden Sun + Prussian Ocean Wave) RGBA icon.
pub fn make_icon_rgba(size: u32, dormant: bool) -> Vec<u8> {
    let mut rgba = vec![0u8; (size * size * 4) as usize];
    let c = (size as f32) * 0.5;
    let r_outer = c - 1.0;

    for y in 0..size {
        for x in 0..size {
            let fx = (x as f32) + 0.5 - c;
            let fy = (y as f32) + 0.5 - c;
            let dist = (fx * fx + fy * fy).sqrt();
            let idx = ((y * size + x) * 4) as usize;
            if dist > r_outer {
                continue;
            }
            let nx = (x as f32) / (size as f32);
            let ny = (y as f32) / (size as f32);

            let (mut r, mut g, mut b) = if ny < 0.56 {
                // Twilight sky
                let t = nx;
                (
                    (120.0 * (1.0 - t) + 28.0 * t) as u8,
                    (52.0 * (1.0 - t) + 34.0 * t) as u8,
                    (66.0 * (1.0 - t) + 78.0 * t) as u8,
                )
            } else {
                // Prussian ocean wave with whitecap crest
                let wave = 0.56 + 0.05 * ((nx * 8.0).sin());
                if ny < wave + 0.07 {
                    (160, 232, 255)
                } else {
                    (12, 72, 132)
                }
            };

            // Golden sun top-left
            let sx = nx - 0.30;
            let sy = ny - 0.30;
            if (sx * sx + sy * sy).sqrt() < 0.16 {
                r = 255;
                g = 192;
                b = 42;
            }

            // Cyan border ring
            if dist > r_outer - 2.0 {
                r = 56;
                g = 189;
                b = 248;
            }

            if dormant {
                // Dim/desaturate cleanly to signal Deep Dormant low-power standby
                let l = ((r as u16 * 3 + g as u16 * 6 + b as u16) / 15) as u8;
                r = l;
                g = l.saturating_add(6);
                b = l.saturating_add(14);
            }

            rgba[idx] = r;
            rgba[idx + 1] = g;
            rgba[idx + 2] = b;
            rgba[idx + 3] = 255;
        }
    }
    rgba
}
