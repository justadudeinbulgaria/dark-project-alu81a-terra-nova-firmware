// SPDX-License-Identifier: GPL-2.0-or-later
//! Tab 5: Local Control REST+SSE API (127.0.0.1:27182), Logitech G HUB Lua & Macro Recipes, Live Request Log.

use eframe::egui::{self, RichText};
use terra_nova_core::games::ghub::{ghub_lua_script, ghub_macro_recipes};

use crate::theme::*;
use crate::ui::{PolledState, TerraNovaUiApp};

pub fn render(app: &mut TerraNovaUiApp, ui: &mut egui::Ui, snap: &PolledState) {
    let mut cfg_changed = false;
    let base = format!("http://127.0.0.1:{}", app.config.api_port);
    let exe_str = std::env::current_exe()
        .map(|p| p.to_string_lossy().into_owned())
        .unwrap_or_else(|_| "terra-nova".into());

    // 1. Local REST + SSE Control API Card
    card_frame().show(ui, |ui| {
        ui.label(RichText::new("Local Loopback Control API (REST + Server-Sent Events · 127.0.0.1 only)").strong().color(CYAN).size(14.0));
        ui.add_space(6.0);
        ui.horizontal_wrapped(|ui| {
            ui.label(RichText::new(format!("Endpoint: {base}/api/v1/")).monospace().color(EMERALD));
            ui.separator();
            if ui.checkbox(&mut app.config.api_require_auth, "Require Bearer Token for External Callers").changed() {
                cfg_changed = true;
            }
            if ui.button("Copy Token").clicked() {
                ui.ctx().copy_text(app.config.api_token.clone());
                app.set_status("Copied API Bearer token to clipboard.");
            }
            if ui.button("Regenerate Token").clicked() {
                app.config.regenerate_token();
                cfg_changed = true;
            }
        });
        ui.add_space(6.0);
        let curl_osd = format!(
            "curl -X POST {base}/api/v1/osd -H 'Content-Type: application/json' -d '{{\"style\":\"bar\",\"row\":\"numbers\",\"level\":75,\"rgb\":[56,189,248],\"duration_ms\":1500}}'"
        );
        ui.horizontal_wrapped(|ui| {
            ui.label(RichText::new("Quick curl / OBS / Stream Deck / Home Assistant example:").color(TEXT_MUTED).size(12.0));
            if ui.button("Copy curl OSD Example").clicked() {
                ui.ctx().copy_text(curl_osd.clone());
                app.set_status("Copied curl OSD command.");
            }
            if ui.button("Copy SSE Stream URL").clicked() {
                ui.ctx().copy_text(format!("{base}/api/v1/events"));
                app.set_status("Copied SSE events URL.");
            }
        });
        ui.label(RichText::new(curl_osd).monospace().size(11.0).color(TEXT_MUTED));
    });

    ui.add_space(10.0);

    // 2. Logitech G HUB Integration (Option A — Zero Extra OS Permissions)
    ui.columns(2, |cols| {
        card_frame().show(&mut cols[0], |ui| {
            ui.label(RichText::new("Logitech G HUB Integration (Zero Extra OS Permissions)").strong().color(CYAN).size(14.0));
            ui.add_space(4.0);
            ui.label(
                RichText::new("1) Paste the Lua script into G HUB -> Game Profile -> Scripting for instant hardware ScrollLock tactical activation.\n2) Bind any Logitech G-key using G HUB 'Launch Application' macros below:")
                    .size(12.0)
                    .color(TEXT_MUTED),
            );
            ui.add_space(6.0);
            if ui.add(egui::Button::new("Copy G HUB Lua Script").fill(CYAN_DARK)).clicked() {
                ui.ctx().copy_text(ghub_lua_script().to_string());
                app.set_status("Copied ghub_terra_nova_bridge.lua to clipboard.");
            }
            ui.add_space(6.0);
            for (title, cmd) in ghub_macro_recipes(&exe_str) {
                ui.horizontal(|ui| {
                    if ui.small_button("Copy").clicked() {
                        ui.ctx().copy_text(cmd.clone());
                        app.set_status(format!("Copied G HUB macro: {title}"));
                    }
                    ui.label(RichText::new(title).size(12.0));
                });
            }
        });

        card_frame().show(&mut cols[1], |ui| {
            ui.label(RichText::new("Recent Local API Requests").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            if snap.api_logs.is_empty() {
                ui.label(RichText::new("No external API calls logged yet.").color(TEXT_MUTED));
            } else {
                egui::ScrollArea::vertical().max_height(220.0).show(ui, |ui| {
                    for e in snap.api_logs.iter().rev() {
                        let col = if e.status < 300 { EMERALD } else if e.status < 500 { AMBER } else { CRIMSON };
                        ui.label(
                            RichText::new(format!("[{}] {} {} -> {}", e.ts, e.method, e.path, e.status))
                                .monospace()
                                .size(11.5)
                                .color(col),
                        );
                    }
                });
            }
        });
    });

    if cfg_changed {
        app.push_config("Local API Config");
    }
}
