// SPDX-License-Identifier: GPL-2.0-or-later
//! Lightweight loopback HTTP client for `--ui` and `--send` CLI macro invocations.

use std::sync::{Arc, Mutex};
use std::time::Duration;

use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use terra_nova_core::api_server::ApiLogEntry;
use terra_nova_core::config::AppConfig;
use terra_nova_core::platform::AudioSourceInfo;
use terra_nova_core::protocol::*;
use terra_nova_core::visualizations::audio_fft::FftSnapshot;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum SendAction {
    Theme(String),
    Osd {
        style: String,
        row: String,
        level: u8,
        rgb: [u8; 3],
        duration_ms: u32,
    },
    Alert {
        r: u8,
        g: u8,
        b: u8,
        duration_ms: u32,
    },
    Layer(Option<u8>),
    Clear,
}

fn parse_rgb_triplet(s: &str) -> Result<[u8; 3], String> {
    let parts: Vec<&str> = s.split(',').collect();
    if parts.len() != 3 {
        return Err(format!("Expected r,g,b triplet, got '{s}'"));
    }
    Ok([
        parts[0].trim().parse::<u8>().map_err(|_| "invalid R")?,
        parts[1].trim().parse::<u8>().map_err(|_| "invalid G")?,
        parts[2].trim().parse::<u8>().map_err(|_| "invalid B")?,
    ])
}

/// Parses concise G HUB / Stream Deck `--send` commands:
/// - `theme:sunset|night|dawn|custom|auto`
/// - `osd:edge_flash:R,G,B[:dur_100ms]`
/// - `osd:bar|pulse|vu:numbers|fn|edges:LEVEL[:R,G,B[:dur_100ms]]`
/// - `alert:R,G,B,dur_100ms`
/// - `layer:4..9|clear`
/// - `clear`
pub fn parse_send_command(input: &str) -> Result<SendAction, String> {
    let trimmed = input.trim();
    if trimmed.eq_ignore_ascii_case("clear") {
        return Ok(SendAction::Clear);
    }
    let parts: Vec<&str> = trimmed.split(':').collect();
    match parts[0].to_ascii_lowercase().as_str() {
        "theme" if parts.len() == 2 => Ok(SendAction::Theme(parts[1].trim().to_ascii_lowercase())),
        "layer" if parts.len() == 2 => {
            if parts[1].eq_ignore_ascii_case("clear") || parts[1].eq_ignore_ascii_case("none") {
                Ok(SendAction::Layer(None))
            } else {
                let l = parts[1].trim().parse::<u8>().map_err(|_| "invalid layer")?;
                Ok(SendAction::Layer(Some(l)))
            }
        }
        "alert" if parts.len() == 2 => {
            let nums: Vec<&str> = parts[1].split(',').collect();
            if nums.len() != 4 {
                return Err("alert requires R,G,B,dur_100ms".into());
            }
            let r = nums[0].trim().parse::<u8>().map_err(|_| "invalid R")?;
            let g = nums[1].trim().parse::<u8>().map_err(|_| "invalid G")?;
            let b = nums[2].trim().parse::<u8>().map_err(|_| "invalid B")?;
            let d = nums[3].trim().parse::<u32>().map_err(|_| "invalid dur")?;
            Ok(SendAction::Alert {
                r,
                g,
                b,
                duration_ms: d.min(250) * 100,
            })
        }
        "osd" if parts.len() >= 3 => {
            let style = parts[1].trim().to_ascii_lowercase();
            if style == "edge_flash" {
                let rgb = parse_rgb_triplet(parts[2])?;
                let d100 = parts
                    .get(3)
                    .and_then(|s| s.trim().parse::<u32>().ok())
                    .unwrap_or(6)
                    .min(250);
                return Ok(SendAction::Osd {
                    style,
                    row: "edges".into(),
                    level: 100,
                    rgb,
                    duration_ms: d100 * 100,
                });
            }
            if parts.len() < 4 {
                return Err("osd:<style>:<row>:<level>[:R,G,B[:dur_100ms]]".into());
            }
            let row = parts[2].trim().to_ascii_lowercase();
            let level = parts[3].trim().parse::<u8>().map_err(|_| "invalid level")?;
            let rgb = if let Some(c) = parts.get(4) {
                parse_rgb_triplet(c)?
            } else {
                [56, 189, 248]
            };
            let d100 = parts
                .get(5)
                .and_then(|s| s.trim().parse::<u32>().ok())
                .unwrap_or(15)
                .min(250);
            Ok(SendAction::Osd {
                style,
                row,
                level: level.min(100),
                rgb,
                duration_ms: d100 * 100,
            })
        }
        _ => Err(format!("Unknown --send command: '{trimmed}'")),
    }
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct DaemonStatusPayload {
    pub connected: bool,
    pub dormant: bool,
    pub dfu_paused: bool,
    pub status: Option<KeyboardStatus>,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct DaemonInfoPayload {
    pub version: String,
    pub os: String,
    pub connected: bool,
    pub dormant: bool,
    pub audio_sources: Vec<AudioSourceInfo>,
}

#[derive(Clone)]
pub struct DaemonIpcClient {
    base_url: String,
    token: Arc<Mutex<String>>,
    agent: ureq::Agent,
}

impl DaemonIpcClient {
    pub fn from_config(cfg: &AppConfig) -> Self {
        Self::new(cfg.api_port, cfg.api_token.clone())
    }

    pub fn new(port: u16, token: String) -> Self {
        let agent = ureq::AgentBuilder::new()
            .timeout(Duration::from_millis(1200))
            .build();
        Self {
            base_url: format!("http://127.0.0.1:{port}"),
            token: Arc::new(Mutex::new(token)),
            agent,
        }
    }

    pub fn set_token(&self, new_token: String) {
        if let Ok(mut g) = self.token.lock() {
            *g = new_token;
        }
    }

    pub fn current_token(&self) -> String {
        self.token.lock().map(|g| g.clone()).unwrap_or_default()
    }

    pub fn get_json(&self, path: &str) -> Result<Value, String> {
        let tok = self.current_token();
        let req = self
            .agent
            .get(&format!("{}{}", self.base_url, path))
            .set("Authorization", &format!("Bearer {tok}"));
        req.call()
            .map_err(|e| e.to_string())?
            .into_json::<Value>()
            .map_err(|e| e.to_string())
    }

    pub fn post_json(&self, path: &str, body: Value) -> Result<Value, String> {
        let tok = self.current_token();
        let req = self
            .agent
            .post(&format!("{}{}", self.base_url, path))
            .set("Authorization", &format!("Bearer {tok}"));
        req.send_json(body)
            .map_err(|e| e.to_string())?
            .into_json::<Value>()
            .map_err(|e| e.to_string())
    }

    pub fn is_daemon_alive(&self) -> bool {
        self.get_json("/api/v1/info").is_ok()
    }

    pub fn get_info(&self) -> Result<DaemonInfoPayload, String> {
        let v = self.get_json("/api/v1/info")?;
        serde_json::from_value(v).map_err(|e| e.to_string())
    }

    pub fn get_status(&self) -> Result<DaemonStatusPayload, String> {
        let v = self.get_json("/api/v1/status")?;
        serde_json::from_value(v).map_err(|e| e.to_string())
    }

    pub fn get_fft(&self) -> Result<FftSnapshot, String> {
        let v = self.get_json("/api/v1/fft")?;
        serde_json::from_value(v["fft"].clone()).map_err(|e| e.to_string())
    }

    pub fn get_health(&self) -> Result<SwitchHealthReport, String> {
        let v = self.get_json("/api/v1/health")?;
        serde_json::from_value(v["health"].clone()).map_err(|e| e.to_string())
    }

    pub fn get_trainer(&self) -> Result<TrainerStats, String> {
        let v = self.get_json("/api/v1/trainer")?;
        serde_json::from_value(v["trainer"].clone()).map_err(|e| e.to_string())
    }

    pub fn get_config(&self) -> Result<AppConfig, String> {
        let v = self.get_json("/api/v1/config")?;
        serde_json::from_value(v["config"].clone()).map_err(|e| e.to_string())
    }

    pub fn save_config(&self, cfg: &AppConfig) -> Result<AppConfig, String> {
        let val = serde_json::to_value(cfg).map_err(|e| e.to_string())?;
        let v = self.post_json("/api/v1/config", val)?;
        let saved: AppConfig = serde_json::from_value(v["config"].clone()).map_err(|e| e.to_string())?;
        // Sync updated Bearer token across all cloned IPC handles (e.g. tn-ui-poll & DFU handoff)
        self.set_token(saved.api_token.clone());
        Ok(saved)
    }

    pub fn get_logs(&self) -> Result<Vec<ApiLogEntry>, String> {
        let v = self.get_json("/api/v1/logs")?;
        serde_json::from_value(v["logs"].clone()).map_err(|e| e.to_string())
    }

    pub fn heartbeat(&self) {
        let _ = self.post_json("/api/v1/ui/heartbeat", json!({}));
    }

    pub fn request_open_ui(&self) -> bool {
        self.post_json("/api/v1/ui/open", json!({})).is_ok()
    }

    pub fn dfu_pause(&self) -> Result<(), String> {
        self.post_json("/api/v1/dfu/pause", json!({})).map(|_| ())
    }

    pub fn dfu_resume(&self) {
        let _ = self.post_json("/api/v1/dfu/resume", json!({}));
    }

    pub fn execute_send(&self, action: &SendAction) -> Result<Value, String> {
        match action {
            SendAction::Theme(name) => self.post_json("/api/v1/theme", json!({ "theme": name })),
            SendAction::Layer(layer) => self.post_json("/api/v1/layer", json!({ "layer": layer })),
            SendAction::Clear => self.post_json("/api/v1/clear", json!({})),
            SendAction::Alert { r, g, b, duration_ms } => self.post_json(
                "/api/v1/alert",
                json!({ "r": r, "g": g, "b": b, "duration_ms": duration_ms }),
            ),
            SendAction::Osd {
                style,
                row,
                level,
                rgb,
                duration_ms,
            } => self.post_json(
                "/api/v1/osd",
                json!({
                    "style": style,
                    "row": row,
                    "level": level,
                    "rgb": rgb,
                    "duration_ms": duration_ms,
                    "trough": true,
                    "fade": true,
                }),
            ),
        }
    }
}
