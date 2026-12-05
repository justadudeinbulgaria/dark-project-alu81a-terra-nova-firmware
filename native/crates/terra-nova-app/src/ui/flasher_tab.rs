// SPDX-License-Identifier: GPL-2.0-or-later
//! Tab 6: Native Direct USB WB32FQ95 DFU Flasher (vendored rusb/libusb) + Release Version Picker.

use std::sync::{Arc, Mutex};
use std::thread;

use eframe::egui::{self, Color32, ProgressBar, RichText, Rounding, Stroke};
use terra_nova_core::dfu::{Wb32Dfu, WB32_FLASH_BASE};
use terra_nova_core::manifest::{
    download_and_verify_release, fetch_release_manifest, sha256_hex, validate_wb32_binary,
    DEFAULT_PAGES_BASE_URL,
};

use crate::theme::*;
use crate::ui::{FlasherUiState, TerraNovaUiApp};

pub fn spawn_fetch_manifest(state: Arc<Mutex<FlasherUiState>>) {
    let _ = thread::spawn(move || {
        if let Ok(mut s) = state.lock() {
            s.manifest_status = "Fetching verified release manifest from GitHub Pages...".into();
        }
        match fetch_release_manifest(DEFAULT_PAGES_BASE_URL) {
            Ok(m) => {
                let first = m.releases.first().cloned();
                if let Ok(mut s) = state.lock() {
                    s.releases = m.releases;
                    s.selected_idx = 0;
                    s.manifest_status = format!("Loaded {} verified releases.", s.releases.len());
                }
                if let Some(entry) = first {
                    spawn_download_release(state, entry);
                }
            }
            Err(e) => {
                if let Ok(mut s) = state.lock() {
                    s.manifest_status = format!("Offline / manifest unavailable ({e}). Choose a local .bin file.");
                }
            }
        }
    });
}

fn spawn_download_release(state: Arc<Mutex<FlasherUiState>>, entry: terra_nova_core::manifest::ReleaseEntry) {
    let _ = thread::spawn(move || {
        if let Ok(mut s) = state.lock() {
            s.fw_source = format!("Downloading & SHA-256 verifying {}...", entry.tag);
            s.fw_bytes = None;
            s.fw_val = None;
            s.fw_sha_verified = false;
        }
        match download_and_verify_release(DEFAULT_PAGES_BASE_URL, &entry) {
            Ok(bytes) => {
                let val = validate_wb32_binary(&bytes);
                if let Ok(mut s) = state.lock() {
                    s.fw_source = format!("Official {} ({}) — {}", entry.tag, entry.date, entry.notes);
                    s.fw_bytes = Some(bytes);
                    s.fw_val = Some(val);
                    s.fw_sha_verified = true;
                }
            }
            Err(e) => {
                if let Ok(mut s) = state.lock() {
                    s.fw_source = format!("Download/verification error: {e}");
                }
            }
        }
    });
}

pub fn render(app: &mut TerraNovaUiApp, ui: &mut egui::Ui) {
    let fs_arc = app.flasher.clone();
    let (busy, releases, sel_idx, manifest_status, fw_source, fw_val, sha_ok, dfu_text, dfu_ready, mut confirm, progress, logs) = {
        let g = fs_arc.lock().unwrap();
        (
            g.busy,
            g.releases.clone(),
            g.selected_idx,
            g.manifest_status.clone(),
            g.fw_source.clone(),
            g.fw_val.clone(),
            g.fw_sha_verified,
            g.dfu_chip_text.clone(),
            g.dfu_ready,
            g.confirm_model,
            g.progress,
            g.logs.clone(),
        )
    };

    // Safety notice
    egui::Frame::none()
        .fill(Color32::from_rgba_unmultiplied(120, 53, 15, 110))
        .stroke(Stroke::new(1.0_f32, AMBER))
        .rounding(Rounding::same(7.0))
        .inner_margin(egui::Margin::same(10.0))
        .show(ui, |ui| {
            ui.label(
                RichText::new("NATIVE WB32FQ95 USB DFU FLASHER (vendored libusb — zero external tools required): Verifies WB32 Chip ID (0x2980), enforces Cortex-M3 vectors, never touches Option Bytes (0x1FFFF800), byte-verifies every 256 B page, and sends Reset separately.")
                    .color(Color32::from_rgb(253, 230, 138))
                    .size(12.0),
            );
        });

    ui.add_space(10.0);

    ui.columns(2, |cols| {
        // 1. Connect & Backup DFU
        card_frame().show(&mut cols[0], |ui| {
            ui.label(RichText::new("1. Enter & Check WB32 ROM DFU (0x342D:0xDFA0)").strong().color(CYAN).size(14.0));
            ui.add_space(4.0);
            ui.label(RichText::new("Hold Fn + Backspace for 1.5 s (works even in Safe Mode) or replug USB-C holding Esc.").size(12.0).color(TEXT_MUTED));
            ui.add_space(6.0);
            ui.add_enabled_ui(!busy, |ui| {
                ui.horizontal_wrapped(|ui| {
                    if ui.add(egui::Button::new("Check DFU Chip Info").fill(CYAN_DARK)).clicked() {
                        let st = fs_arc.clone();
                        let ipc = app.ipc.clone();
                        let _ = thread::spawn(move || {
                            let _ = ipc.dfu_pause();
                            let res = Wb32Dfu::open_usb().and_then(|mut d| d.get_chip_info());
                            ipc.dfu_resume();
                            if let Ok(mut g) = st.lock() {
                                match res {
                                    Ok(info) => {
                                        g.dfu_ready = info.wb32_match;
                                        let msg = format!(
                                            "WB32 DFU OK · Boot v{} · Chip 0x{:08X} ({}) · Flash {} KB · SRAM {} KB",
                                            info.bootloader_version,
                                            info.chip_id,
                                            if info.wb32_match { "VERIFIED WB32FQ95" } else { "UNEXPECTED CHIP" },
                                            info.flash_size >> 10,
                                            info.sram_size >> 10
                                        );
                                        g.dfu_chip_text = msg.clone();
                                        g.logs.push(msg);
                                    }
                                    Err(e) => {
                                        g.dfu_ready = false;
                                        g.dfu_chip_text = format!("DFU check: {e}");
                                        g.logs.push(format!("DFU check: {e}"));
                                    }
                                }
                            }
                        });
                    }
                    if ui.button("Backup Current Flash (128 KB)").clicked() {
                        if let Some(save_path) = rfd::FileDialog::new()
                            .set_file_name("terra_nova_flash_backup.bin")
                            .add_filter("Binary", &["bin"])
                            .save_file()
                        {
                            let st = fs_arc.clone();
                            let ipc = app.ipc.clone();
                            let _ = thread::spawn(move || {
                                if let Ok(mut g) = st.lock() {
                                    g.busy = true;
                                    g.progress = 0.0;
                                    g.logs.push("Pausing HID daemon and reading 128 KB flash backup...".into());
                                }
                                let _ = ipc.dfu_pause();
                                let res = Wb32Dfu::open_usb().and_then(|mut d| {
                                    let st_p = st.clone();
                                    d.read_flash(WB32_FLASH_BASE, 131_072, move |done, total| {
                                        if let Ok(mut g) = st_p.lock() {
                                            g.progress = (done as f32) / (total as f32);
                                        }
                                    })
                                });
                                ipc.dfu_resume();
                                if let Ok(mut g) = st.lock() {
                                    match res {
                                        Ok(data) => {
                                            let sha = sha256_hex(&data);
                                            match std::fs::write(&save_path, &data) {
                                                Ok(()) => g.logs.push(format!("BACKUP SAVED: {} (131,072 B · SHA-256: {sha})", save_path.display())),
                                                Err(e) => g.logs.push(format!("Backup write error: {e}")),
                                            }
                                        }
                                        Err(e) => g.logs.push(format!("BACKUP ERROR: {e}")),
                                    }
                                    g.busy = false;
                                }
                            });
                        }
                    }
                    if ui.button("Reset DFU Only").clicked() {
                        let st = fs_arc.clone();
                        let ipc = app.ipc.clone();
                        let _ = thread::spawn(move || {
                            let _ = ipc.dfu_pause();
                            let res = Wb32Dfu::open_usb().and_then(|mut d| d.reset_device(1000));
                            ipc.dfu_resume();
                            if let Ok(mut g) = st.lock() {
                                match res {
                                    Ok(()) => {
                                        g.dfu_ready = false;
                                        g.logs.push("DFU RESET sent — keyboard rebooting.".into());
                                    }
                                    Err(e) => g.logs.push(format!("RESET ERROR: {e}")),
                                }
                            }
                        });
                    }
                });
            });
            ui.add_space(6.0);
            ui.label(RichText::new(dfu_text).monospace().size(11.5).color(if dfu_ready { EMERALD } else { TEXT_MUTED }));
        });

        // 2. Release Version Picker & Local .bin
        card_frame().show(&mut cols[1], |ui| {
            ui.label(RichText::new("2. Select & Validate Firmware (Upgrade or Rollback)").strong().color(CYAN).size(14.0));
            ui.add_space(6.0);
            ui.horizontal_wrapped(|ui| {
                if !releases.is_empty() {
                    let mut chosen = sel_idx.min(releases.len() - 1);
                    let cur_txt = format!(
                        "{}{} ({})",
                        releases[chosen].tag,
                        if releases[chosen].latest { " [Latest]" } else { " [Rollback]" },
                        releases[chosen].date
                    );
                    egui::ComboBox::from_id_salt("fw_ver_combo")
                        .selected_text(cur_txt)
                        .show_ui(ui, |ui| {
                            for (i, r) in releases.iter().enumerate() {
                                let t = format!("{}{} — {:.1} KB", r.tag, if r.latest { " (Latest)" } else { " (Rollback)" }, (r.size as f32) / 1024.0);
                                if ui.selectable_value(&mut chosen, i, t).clicked() {
                                    if let Ok(mut g) = fs_arc.lock() {
                                        g.selected_idx = i;
                                    }
                                    spawn_download_release(fs_arc.clone(), r.clone());
                                }
                            }
                        });
                }
                if ui.button("Refresh Releases").clicked() {
                    spawn_fetch_manifest(fs_arc.clone());
                }
                if ui.button("Choose Local .bin").clicked() {
                    if let Some(path) = rfd::FileDialog::new().add_filter("WB32 Binary", &["bin"]).pick_file() {
                        if let Ok(bytes) = std::fs::read(&path) {
                            let val = validate_wb32_binary(&bytes);
                            if let Ok(mut g) = fs_arc.lock() {
                                g.fw_source = format!("Local file: {}", path.display());
                                g.fw_bytes = Some(bytes);
                                g.fw_val = Some(val);
                                g.fw_sha_verified = false;
                            }
                        }
                    }
                }
            });
            ui.add_space(4.0);
            ui.label(RichText::new(if fw_source.is_empty() { manifest_status } else { fw_source }).size(11.5).color(TEXT_MUTED));
            if let Some(val) = &fw_val {
                let txt = format!(
                    "{}: {}{}",
                    if val.valid { "PASS" } else { "REJECTED" },
                    val.message,
                    if sha_ok { " · SHA-256 VERIFIED" } else { "" }
                );
                ui.label(RichText::new(txt).size(12.0).strong().color(if val.valid { EMERALD } else { CRIMSON }));
                ui.label(RichText::new(format!("SHA-256: {}", val.sha256)).monospace().size(11.0).color(TEXT_MUTED));
            }
        });
    });

    ui.add_space(10.0);

    // 3. Flash Action & Console Log
    card_frame().show(ui, |ui| {
        ui.label(RichText::new("3. Flash & Byte-Verify Firmware").strong().color(CYAN).size(14.0));
        ui.add_space(6.0);
        if ui
            .checkbox(
                &mut confirm,
                "I confirm my keyboard is a Dark Project ALU81A Terra Nova V1 ANSI (WB32FQ95, 0x342D:0xDFA0) and I will not unplug USB-C during flashing.",
            )
            .changed()
        {
            if let Ok(mut g) = fs_arc.lock() {
                g.confirm_model = confirm;
            }
        }
        ui.add_space(6.0);
        let can_flash = !busy && confirm && fw_val.as_ref().map(|v| v.valid).unwrap_or(false);
        ui.horizontal(|ui| {
            if ui
                .add_enabled(can_flash, egui::Button::new("Flash Firmware & Verify (Per-Page Readback + Reset)").fill(Color32::from_rgb(185, 28, 28)))
                .clicked()
            {
                let st = fs_arc.clone();
                let ipc = app.ipc.clone();
                let maybe_bytes = st.lock().ok().and_then(|g| g.fw_bytes.clone());
                if let Some(bytes) = maybe_bytes {
                    let _ = thread::spawn(move || {
                        if let Ok(mut g) = st.lock() {
                            g.busy = true;
                            g.progress = 0.0;
                            g.logs.push("Pausing HID daemon and opening WB32 DFU (0x342D:0xDFA0)...".into());
                        }
                        let _ = ipc.dfu_pause();
                        let res = Wb32Dfu::open_usb().and_then(|mut d| {
                            let st_p = st.clone();
                            let st_l = st.clone();
                            d.flash_and_verify(
                                &bytes,
                                true,
                                move |page, total| {
                                    if let Ok(mut g) = st_p.lock() {
                                        g.progress = (page as f32) / (total.max(1) as f32);
                                    }
                                },
                                move |line| {
                                    if let Ok(mut g) = st_l.lock() {
                                        g.logs.push(line.to_string());
                                    }
                                },
                            )
                        });
                        ipc.dfu_resume();
                        if let Ok(mut g) = st.lock() {
                            match res {
                                Ok(()) => {
                                    g.dfu_ready = false;
                                    g.progress = 1.0;
                                    g.logs.push("DONE! Keyboard rebooting into newly verified firmware.".into());
                                }
                                Err(e) => g.logs.push(format!("FLASH ERROR: {e} (keyboard remains safely in ROM DFU)")),
                            }
                            g.busy = false;
                        }
                    });
                }
            }
            ui.add(ProgressBar::new(progress).show_percentage().desired_width(220.0));
        });

        ui.add_space(6.0);
        egui::Frame::none()
            .fill(Color32::from_rgb(9, 16, 29))
            .stroke(Stroke::new(1.0_f32, BORDER))
            .rounding(Rounding::same(6.0))
            .inner_margin(egui::Margin::same(8.0))
            .show(ui, |ui| {
                egui::ScrollArea::vertical().max_height(145.0).stick_to_bottom(true).show(ui, |ui| {
                    for line in &logs {
                        ui.label(RichText::new(line).monospace().size(11.5).color(Color32::from_rgb(203, 213, 225)));
                    }
                });
            });
    });
}
