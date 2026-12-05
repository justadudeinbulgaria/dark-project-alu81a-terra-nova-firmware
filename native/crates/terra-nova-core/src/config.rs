// SPDX-License-Identifier: GPL-2.0-or-later
//! Persistent OS-native JSON configuration for Terra Nova Daemon & Control Center.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

use directories::ProjectDirs;
use serde::{Deserialize, Serialize};

use crate::protocol::CustomThemePalette;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AudioVizMode {
    SeascapeRipples,
    VuMeterFn,
    VuMeterNumbers,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum MetricsKind {
    Cpu,
    Ram,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct AppConfig {
    pub api_enabled: bool,
    pub api_port: u16,
    pub api_require_auth: bool,
    pub api_token: String,

    pub volume_osd_enabled: bool,
    pub audio_viz_enabled: bool,
    pub audio_viz_mode: AudioVizMode,
    pub audio_source_id: String,
    pub audio_sensitivity: f32,

    pub metrics_bar_enabled: bool,
    pub metrics_kind: MetricsKind,
    pub media_osd_enabled: bool,
    pub focus_flash_enabled: bool,
    pub auto_time_theme: bool,

    pub cs2_gsi_enabled: bool,
    pub cs2_gsi_port: u16,
    pub dota2_gsi_enabled: bool,
    pub dota2_gsi_port: u16,
    pub lol_live_enabled: bool,
    pub standard_mode_game_mirror: bool,

    pub launch_at_login: bool,
    pub reapply_custom_on_wake: bool,
    pub custom_palette: CustomThemePalette,
    pub app_layers: BTreeMap<String, u8>,
}

fn generate_token_hex() -> String {
    let mut bytes = [0u8; 16];
    let _ = getrandom::getrandom(&mut bytes);
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}

impl Default for AppConfig {
    fn default() -> Self {
        let mut app_layers = BTreeMap::new();
        app_layers.insert("code".into(), 4);
        app_layers.insert("code.exe".into(), 4);
        app_layers.insert("visual studio code".into(), 4);
        Self {
            api_enabled: true,
            api_port: 27182,
            api_require_auth: false,
            api_token: generate_token_hex(),
            volume_osd_enabled: true,
            audio_viz_enabled: false,
            audio_viz_mode: AudioVizMode::SeascapeRipples,
            audio_source_id: "system_loopback".into(),
            audio_sensitivity: 1.2,
            metrics_bar_enabled: false,
            metrics_kind: MetricsKind::Cpu,
            media_osd_enabled: true,
            focus_flash_enabled: false,
            auto_time_theme: false,
            cs2_gsi_enabled: true,
            cs2_gsi_port: 59873,
            dota2_gsi_enabled: false,
            dota2_gsi_port: 59874,
            lol_live_enabled: false,
            standard_mode_game_mirror: true,
            launch_at_login: false,
            reapply_custom_on_wake: false,
            custom_palette: CustomThemePalette::default(),
            app_layers,
        }
    }
}

impl AppConfig {
    pub fn default_config_path() -> PathBuf {
        if let Some(proj) = ProjectDirs::from("io", "terranova", "TerraNova") {
            return proj.config_dir().join("config.json");
        }
        PathBuf::from("terra_nova_config.json")
    }

    pub fn load_or_default(path: &Path) -> Self {
        if let Ok(text) = std::fs::read_to_string(path) {
            if let Ok(mut cfg) = serde_json::from_str::<Self>(&text) {
                if cfg.api_token.len() < 16 {
                    cfg.api_token = generate_token_hex();
                }
                return cfg;
            }
        }
        Self::default()
    }

    pub fn save(&self, path: &Path) -> Result<(), String> {
        if let Some(parent) = path.parent() {
            std::fs::create_dir_all(parent).map_err(|e| e.to_string())?;
        }
        let body = serde_json::to_string_pretty(self).map_err(|e| e.to_string())?;
        std::fs::write(path, body).map_err(|e| e.to_string())
    }

    pub fn regenerate_token(&mut self) -> String {
        self.api_token = generate_token_hex();
        self.api_token.clone()
    }
}
