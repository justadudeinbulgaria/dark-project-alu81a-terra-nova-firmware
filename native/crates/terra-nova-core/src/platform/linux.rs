// SPDX-License-Identifier: GPL-2.0-or-later
//! Linux platform integration (PipeWire/PulseAudio volume, Hyprland/Sway/i3/KDE/X11 active app, MPRIS2, autostart).

use std::path::{Path, PathBuf};
use std::process::Command;

use crate::platform::{AudioCaptureGuard, VolumeState};

pub fn get_system_volume() -> Option<VolumeState> {
    // Try PipeWire wpctl first
    if let Ok(out) = Command::new("wpctl")
        .args(["get-volume", "@DEFAULT_AUDIO_SINK@"])
        .output()
    {
        if out.status.success() {
            let s = String::from_utf8_lossy(&out.stdout);
            let muted = s.contains("[MUTED]");
            for tok in s.split_whitespace() {
                if let Ok(v) = tok.parse::<f32>() {
                    return Some(VolumeState {
                        pct: (v.clamp(0.0, 1.5) * 100.0).min(100.0).round() as u8,
                        muted,
                    });
                }
            }
        }
    }
    // Fallback to pactl (PulseAudio / PipeWire-Pulse)
    if let Ok(out) = Command::new("pactl")
        .args(["get-sink-volume", "@DEFAULT_SINK@"])
        .output()
    {
        if out.status.success() {
            let s = String::from_utf8_lossy(&out.stdout);
            let pct = s
                .split('%')
                .next()
                .and_then(|part| part.split_whitespace().last())
                .and_then(|n| n.parse::<u8>().ok())?;
            let muted = Command::new("pactl")
                .args(["get-sink-mute", "@DEFAULT_SINK@"])
                .output()
                .ok()
                .map(|o| String::from_utf8_lossy(&o.stdout).contains("yes"))
                .unwrap_or(false);
            return Some(VolumeState {
                pct: pct.min(100),
                muted,
            });
        }
    }
    None
}

pub fn get_foreground_app() -> Option<String> {
    if std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE").is_some() {
        if let Ok(out) = Command::new("hyprctl").args(["activewindow", "-j"]).output() {
            if out.status.success() {
                if let Ok(v) = serde_json::from_slice::<serde_json::Value>(&out.stdout) {
                    if let Some(cls) = v.get("class").and_then(|c| c.as_str()) {
                        if !cls.is_empty() {
                            return Some(cls.to_string());
                        }
                    }
                }
            }
        }
    }
    if let Ok(out) = Command::new("xdotool")
        .args(["getactivewindow", "getwindowclassname"])
        .output()
    {
        if out.status.success() {
            let s = String::from_utf8_lossy(&out.stdout).trim().to_string();
            if !s.is_empty() {
                return Some(s);
            }
        }
    }
    None
}

pub fn os_media_session_title() -> Option<String> {
    let out = Command::new("playerctl")
        .args(["metadata", "--format", "{{artist}} - {{title}}"])
        .output()
        .ok()?;
    if !out.status.success() {
        return None;
    }
    let s = String::from_utf8_lossy(&out.stdout).trim().to_string();
    if s.is_empty() || s == "-" {
        None
    } else {
        Some(s)
    }
}

pub fn detect_steam_roots() -> Vec<PathBuf> {
    let mut roots = Vec::new();
    if let Ok(home) = std::env::var("HOME") {
        let h = PathBuf::from(home);
        for rel in [
            ".local/share/Steam",
            ".steam/steam",
            ".var/app/com.valvesoftware.Steam/.local/share/Steam",
        ] {
            let p = h.join(rel);
            if p.exists() {
                roots.push(p);
            }
        }
    }
    roots
}

fn autostart_path() -> Option<PathBuf> {
    let home = std::env::var("HOME").ok()?;
    Some(PathBuf::from(home).join(".config/autostart/terra-nova.desktop"))
}

pub fn is_launch_at_login_enabled() -> bool {
    autostart_path().map(|p| p.exists()).unwrap_or(false)
}

pub fn set_launch_at_login(enabled: bool, exe_path: &Path) -> Result<(), String> {
    let path = autostart_path().ok_or_else(|| "HOME not set".to_string())?;
    if !enabled {
        if path.exists() {
            std::fs::remove_file(&path).map_err(|e| e.to_string())?;
        }
        return Ok(());
    }
    if let Some(parent) = path.parent() {
        std::fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    }
    let desktop = format!(
        "[Desktop Entry]\nType=Application\nName=Terra Nova Control Center\nExec=\"{}\" --minimized\nX-GNOME-Autostart-enabled=true\n",
        exe_path.to_string_lossy()
    );
    std::fs::write(&path, desktop).map_err(|e| e.to_string())
}

pub fn start_system_loopback(
    on_samples: Box<dyn FnMut(&[f32], u32) + Send>,
) -> Result<AudioCaptureGuard, String> {
    crate::platform::start_cpal_linux_monitor(on_samples)
}
