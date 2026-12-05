// SPDX-License-Identifier: GPL-2.0-or-later
//! Exact 32-byte RawHID (0xFF60) v3 protocol codec, 81-key ANSI layout, and Seascape presets
//! for Dark Project ALU81A Terra Nova (V1, WB32FQ95).

use serde::{Deserialize, Serialize};

pub const VENDOR_ID: u16 = 0x342D;
pub const PRODUCT_ID: u16 = 0xE40B;
pub const DFU_PID: u16 = 0xDFA0;
pub const RAWHID_USAGE_PAGE: u16 = 0xFF60;
pub const REPORT_SIZE: usize = 32;

pub const VENDOR_PREFIX: u8 = 0xFC;
pub const TACTICAL_PREFIX: u8 = 0xAB;

pub const CMD_GET_STATUS: u8 = 0x01;
pub const CMD_SET_APP_LAYER: u8 = 0x02;
pub const CMD_SET_ALERT: u8 = 0x03;
pub const CMD_SET_RUNTIME_FLAGS: u8 = 0x04;
pub const CMD_SET_TACTICAL: u8 = 0x05;
pub const CMD_GET_TRAINER_STATS: u8 = 0x06;
pub const CMD_RESET_TRAINER_STATS: u8 = 0x07;
pub const CMD_SET_THEME: u8 = 0x08;
pub const CMD_GET_HEALTH: u8 = 0x09;
pub const CMD_RESET_HEALTH: u8 = 0x0A;
pub const CMD_SET_CUSTOM_THEME: u8 = 0x0B;
pub const CMD_AUDIO_PULSE: u8 = 0x0C;
pub const CMD_SET_OSD_BAR: u8 = 0x0D;

pub fn dev_name(id: u8) -> &'static str {
    match id {
        0 => "USB",
        1 => "BT1",
        2 => "BT2",
        3 => "BT3",
        4 => "BT4",
        5 => "BT5",
        6 => "2.4G",
        _ => "UNK",
    }
}

pub fn socd_mode_name(id: u8) -> &'static str {
    match id {
        0 => "OFF",
        1 => "NEUTRAL",
        2 => "LAST",
        _ => "OFF",
    }
}

pub fn theme_name(id: u8) -> &'static str {
    match id {
        0 => "sunset",
        1 => "night",
        2 => "dawn",
        3 => "custom",
        _ => "sunset",
    }
}

pub fn theme_id_from_name(name: &str) -> Option<u8> {
    match name.trim().to_ascii_lowercase().as_str() {
        "sunset" => Some(0),
        "night" => Some(1),
        "dawn" => Some(2),
        "custom" => Some(3),
        _ => None,
    }
}

pub fn theme_for_hour(hour: u32) -> u8 {
    let h = hour % 24;
    if (5..=10).contains(&h) {
        2 // dawn
    } else if (11..=19).contains(&h) {
        0 // sunset
    } else {
        1 // night
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct KeyboardStatus {
    pub active_layer: u8,
    pub default_os: u8,
    pub transport_dev: u8,
    pub battery_pct: u8,
    pub charging: bool,
    pub gaming_mode: bool,
    pub socd_ad: bool,
    pub socd_ws: bool,
    pub socd_ad_mode: u8,
    pub socd_ws_mode: u8,
    pub debounce_mode: u8,
    pub tactical_active: bool,
    pub active_slot: u8,
    pub c4_leds: u8,
    pub app_layer: u8,
    pub rf_state: u8,
    pub usb_powered: bool,
    pub rgb_user_off: bool,
    pub trainer_on: bool,
    pub bhop_streak: u8,
    pub seascape_theme: u8,
    pub debounce_ms: u8,
    pub safe_mode: bool,
    pub wpm_live: u8,
    pub wpm_peak: u8,
    pub rain_enabled: bool,
    pub trainer_strict: bool,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct TrainerStats {
    pub strafe_total: u16,
    pub strafe_perf: u16,
    pub strafe_overlaps: u16,
    pub strafe_gap_sum_ms: u32,
    pub strafe_perf_pct: f32,
    pub strafe_avg_gap_ms: f32,
    pub bhop_attempts: u16,
    pub bhop_perf: u16,
    pub bhop_best_streak: u8,
    pub bhop_perf_pct: f32,
    pub cj_attempts: u16,
    pub cj_perf: u16,
    pub cj_perf_pct: f32,
    pub jb_attempts: u16,
    pub jb_hits: u16,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ChatterKey {
    pub row: u8,
    pub col: u8,
    pub count: u8,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SwitchHealthReport {
    pub total_chatter: u16,
    pub top_keys: Vec<ChatterKey>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct CustomThemePalette {
    pub sun: [u8; 3],
    pub sky_left: [u8; 3],
    pub sky_right: [u8; 3],
    pub cloud: [u8; 3],
    pub ocean_top: [u8; 3],
    pub ocean_deep: [u8; 3],
    pub glint: [u8; 3],
}

impl Default for CustomThemePalette {
    fn default() -> Self {
        CUSTOM_PRESETS[0].1
    }
}

const CUSTOM_PRESETS: &[(&str, CustomThemePalette)] = &[
    (
        "bioluminescent",
        CustomThemePalette {
            sun: [80, 255, 235],
            sky_left: [52, 24, 96],
            sky_right: [14, 18, 52],
            cloud: [160, 240, 255],
            ocean_top: [16, 138, 168],
            ocean_deep: [2, 14, 42],
            glint: [80, 255, 215],
        },
    ),
    (
        "synthwave",
        CustomThemePalette {
            sun: [255, 195, 30],
            sky_left: [195, 32, 120],
            sky_right: [36, 14, 92],
            cloud: [255, 140, 235],
            ocean_top: [16, 175, 215],
            ocean_deep: [18, 6, 48],
            glint: [255, 80, 190],
        },
    ),
    (
        "emerald_fjord",
        CustomThemePalette {
            sun: [180, 255, 215],
            sky_left: [16, 86, 74],
            sky_right: [10, 24, 42],
            cloud: [140, 245, 200],
            ocean_top: [14, 120, 110],
            ocean_deep: [2, 20, 28],
            glint: [105, 255, 180],
        },
    ),
    (
        "volcanic_ember",
        CustomThemePalette {
            sun: [255, 125, 20],
            sky_left: [140, 26, 18],
            sky_right: [32, 10, 22],
            cloud: [255, 175, 110],
            ocean_top: [165, 48, 22],
            ocean_deep: [26, 6, 10],
            glint: [255, 190, 50],
        },
    ),
    (
        "arctic_ice",
        CustomThemePalette {
            sun: [235, 248, 255],
            sky_left: [58, 115, 165],
            sky_right: [18, 34, 68],
            cloud: [225, 242, 255],
            ocean_top: [36, 145, 210],
            ocean_deep: [4, 22, 54],
            glint: [210, 245, 255],
        },
    ),
];

pub fn custom_theme_presets() -> &'static [(&'static str, CustomThemePalette)] {
    CUSTOM_PRESETS
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum OsdStyle {
    Bar,
    Pulse,
    EdgeFlash,
    Vu,
    Clear,
}

impl OsdStyle {
    pub fn to_wire(self) -> u8 {
        match self {
            Self::Bar => 0,
            Self::Pulse => 1,
            Self::EdgeFlash => 2,
            Self::Vu => 3,
            Self::Clear => 0xFF,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum OsdRow {
    Fn,
    Numbers,
    Edges,
}

impl OsdRow {
    pub fn to_wire(self) -> u8 {
        match self {
            Self::Fn => 0,
            Self::Numbers => 1,
            Self::Edges => 2,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct OsdBarRequest {
    pub style: OsdStyle,
    pub row_sel: OsdRow,
    pub level: u8,
    pub rgb: [u8; 3],
    pub dur_100ms: u8,
    pub trough: bool,
    pub fade: bool,
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct TacticalState {
    pub active: bool,
    pub slot: u8,
    pub c4_leds: u8,
    pub ammo_low: bool,
    pub hp_pct: u8,
    pub flash_lvl: u8,
    pub defuse_kit: bool,
    pub kill_pulse: bool,
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct RuntimeFlagsPatch {
    pub socd_ad: Option<u8>,
    pub socd_ws: Option<u8>,
    pub debounce_mode: Option<u8>,
    pub debounce_ms: Option<u8>,
    pub trainer_strict: Option<bool>,
    pub rain: Option<bool>,
}

pub fn build_get_status() -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_GET_STATUS;
    b
}

pub fn build_set_app_layer(layer: Option<u8>) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_APP_LAYER;
    b[2] = layer.unwrap_or(0xFF);
    b
}

pub fn build_set_alert(r: u8, g: u8, b_ch: u8, dur_100ms: u8) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_ALERT;
    b[2] = r;
    b[3] = g;
    b[4] = b_ch;
    b[5] = dur_100ms.min(250);
    b
}

pub fn build_set_runtime_flags(patch: &RuntimeFlagsPatch) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_RUNTIME_FLAGS;
    b[2] = patch.socd_ad.map(|v| v.min(2)).unwrap_or(0xFF);
    b[3] = patch.socd_ws.map(|v| v.min(2)).unwrap_or(0xFF);
    b[4] = patch.debounce_mode.map(|v| u8::from(v != 0)).unwrap_or(0xFF);
    b[5] = patch.debounce_ms.map(|v| v.clamp(3, 15)).unwrap_or(0xFF);
    b[6] = match patch.trainer_strict {
        Some(true) => 2,
        Some(false) => 1,
        None => 0xFF,
    };
    b[7] = match patch.rain {
        Some(true) => 2,
        Some(false) => 1,
        None => 0xFF,
    };
    b
}

pub fn build_set_tactical(t: &TacticalState) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    let flags = u8::from(t.ammo_low)
        | (u8::from(t.defuse_kit) << 1)
        | (u8::from(t.kill_pulse) << 2);
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_TACTICAL;
    b[2] = u8::from(t.active);
    b[3] = t.slot.min(5);
    b[4] = t.c4_leds.min(12);
    b[5] = flags;
    b[6] = t.hp_pct.min(100);
    b[7] = t.flash_lvl;
    b
}

pub fn build_get_trainer_stats() -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_GET_TRAINER_STATS;
    b
}

pub fn build_reset_trainer_stats() -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_RESET_TRAINER_STATS;
    b
}

pub fn build_set_theme(theme_id: u8) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_THEME;
    b[2] = theme_id % 4;
    b
}

pub fn build_get_health() -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_GET_HEALTH;
    b
}

pub fn build_reset_health() -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_RESET_HEALTH;
    b
}

pub fn build_set_custom_theme(pal: &CustomThemePalette, apply_now: bool) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_CUSTOM_THEME;
    b[2] = u8::from(apply_now);
    b[3..6].copy_from_slice(&pal.sun);
    b[6..9].copy_from_slice(&pal.sky_left);
    b[9..12].copy_from_slice(&pal.sky_right);
    b[12..15].copy_from_slice(&pal.cloud);
    b[15..18].copy_from_slice(&pal.ocean_top);
    b[18..21].copy_from_slice(&pal.ocean_deep);
    b[21..24].copy_from_slice(&pal.glint);
    b
}

pub fn build_audio_pulse(energy: u8, beat: bool, col_hint: u8) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_AUDIO_PULSE;
    b[2] = energy;
    b[3] = u8::from(beat);
    b[4] = if col_hint < 15 { col_hint } else { 0xFF };
    b
}

pub fn build_set_osd_bar(req: &OsdBarRequest) -> [u8; REPORT_SIZE] {
    let mut b = [0u8; REPORT_SIZE];
    let flags = u8::from(req.trough) | (u8::from(req.fade) << 1);
    b[0] = VENDOR_PREFIX;
    b[1] = CMD_SET_OSD_BAR;
    b[2] = req.style.to_wire();
    b[3] = req.row_sel.to_wire();
    b[4] = req.level.min(100);
    b[5] = req.rgb[0];
    b[6] = req.rgb[1];
    b[7] = req.rgb[2];
    b[8] = req.dur_100ms.min(250);
    b[9] = flags;
    b
}

pub fn parse_status_reply(bytes: &[u8]) -> Option<KeyboardStatus> {
    if bytes.len() < 13 || bytes[0] != VENDOR_PREFIX || bytes[1] != CMD_GET_STATUS {
        return None;
    }
    let sf = bytes[8];
    let socd_ad = (sf & 0x01) != 0;
    let socd_ws = (sf & 0x02) != 0;
    let mut ad_mode = (sf >> 2) & 0x03;
    let mut ws_mode = (sf >> 4) & 0x03;
    if ad_mode == 0 && socd_ad {
        ad_mode = 2;
    }
    if ws_mode == 0 && socd_ws {
        ws_mode = 2;
    }
    let has_ext = bytes.len() >= 21 && bytes[20] != 0;
    let has_v3 = bytes.len() >= 26 && has_ext;

    Some(KeyboardStatus {
        active_layer: bytes[2],
        default_os: bytes[3],
        transport_dev: bytes[4],
        battery_pct: bytes[5],
        charging: bytes[6] != 0,
        gaming_mode: bytes[7] != 0,
        socd_ad,
        socd_ws,
        socd_ad_mode: ad_mode,
        socd_ws_mode: ws_mode,
        debounce_mode: bytes[9],
        tactical_active: bytes[10] != 0,
        active_slot: bytes[11],
        c4_leds: bytes[12],
        app_layer: bytes.get(13).copied().unwrap_or(0xFF),
        rf_state: bytes.get(14).copied().unwrap_or(0),
        usb_powered: if has_ext { bytes[15] != 0 } else { bytes[4] == 0 },
        rgb_user_off: has_ext && bytes[16] != 0,
        trainer_on: has_ext && bytes[17] != 0,
        bhop_streak: if has_ext { bytes[18] } else { 0 },
        seascape_theme: if has_ext { bytes[19] } else { 0 },
        debounce_ms: if has_ext { bytes[20] } else { 5 },
        safe_mode: has_v3 && bytes[21] != 0,
        wpm_live: if has_v3 { bytes[22] } else { 0 },
        wpm_peak: if has_v3 { bytes[23] } else { 0 },
        rain_enabled: has_v3 && bytes[24] != 0,
        trainer_strict: has_v3 && bytes[25] != 0,
    })
}

pub fn parse_trainer_stats_reply(bytes: &[u8]) -> Option<TrainerStats> {
    if bytes.len() < 25 || bytes[0] != VENDOR_PREFIX || bytes[1] != CMD_GET_TRAINER_STATS {
        return None;
    }
    let u16le = |i: usize| u16::from_le_bytes([bytes[i], bytes[i + 1]]);
    let u32le = |i: usize| u32::from_le_bytes([bytes[i], bytes[i + 1], bytes[i + 2], bytes[i + 3]]);

    let strafe_total = u16le(2);
    let strafe_perf = u16le(4);
    let strafe_overlaps = u16le(6);
    let strafe_gap_sum_ms = u32le(8);
    let bhop_attempts = u16le(12);
    let bhop_perf = u16le(14);
    let bhop_best_streak = bytes[16];
    let cj_attempts = u16le(17);
    let cj_perf = u16le(19);
    let jb_attempts = u16le(21);
    let jb_hits = u16le(23);

    Some(TrainerStats {
        strafe_total,
        strafe_perf,
        strafe_overlaps,
        strafe_gap_sum_ms,
        strafe_perf_pct: if strafe_total > 0 {
            100.0 * (strafe_perf as f32) / (strafe_total as f32)
        } else {
            0.0
        },
        strafe_avg_gap_ms: if strafe_total > 0 {
            (strafe_gap_sum_ms as f32) / (strafe_total as f32)
        } else {
            0.0
        },
        bhop_attempts,
        bhop_perf,
        bhop_best_streak,
        bhop_perf_pct: if bhop_attempts > 0 {
            100.0 * (bhop_perf as f32) / (bhop_attempts as f32)
        } else {
            0.0
        },
        cj_attempts,
        cj_perf,
        cj_perf_pct: if cj_attempts > 0 {
            100.0 * (cj_perf as f32) / (cj_attempts as f32)
        } else {
            0.0
        },
        jb_attempts,
        jb_hits,
    })
}

pub fn parse_health_reply(bytes: &[u8]) -> Option<SwitchHealthReport> {
    if bytes.len() < 29 || bytes[0] != VENDOR_PREFIX || bytes[1] != CMD_GET_HEALTH {
        return None;
    }
    let total_chatter = u16::from_le_bytes([bytes[2], bytes[3]]);
    let count = (bytes[4] as usize).min(8);
    let mut top_keys = Vec::with_capacity(count);
    for i in 0..count {
        let base = 5 + i * 3;
        top_keys.push(ChatterKey {
            row: bytes[base],
            col: bytes[base + 1],
            count: bytes[base + 2],
        });
    }
    Some(SwitchHealthReport {
        total_chatter,
        top_keys,
    })
}

#[derive(Debug, Clone, Copy)]
pub struct KeyDef {
    pub row: u8,
    pub col: u8,
    pub label: &'static str,
    pub x: f32,
    pub y: f32,
    pub w: f32,
}

pub const TERRA_NOVA_81_LAYOUT: [KeyDef; 81] = [
    // Row 0
    KeyDef { row: 0, col: 0, label: "Esc", x: 0.0, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 1, label: "F1", x: 1.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 2, label: "F2", x: 2.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 3, label: "F3", x: 3.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 4, label: "F4", x: 4.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 5, label: "F5", x: 6.0, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 6, label: "F6", x: 7.0, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 7, label: "F7", x: 8.0, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 8, label: "F8", x: 9.0, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 9, label: "F9", x: 10.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 10, label: "F10", x: 11.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 11, label: "F11", x: 12.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 12, label: "F12", x: 13.5, y: 0.0, w: 1.0 },
    KeyDef { row: 0, col: 13, label: "Del", x: 15.0, y: 0.0, w: 1.0 },
    // Row 1
    KeyDef { row: 1, col: 0, label: "~", x: 0.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 1, label: "1", x: 1.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 2, label: "2", x: 2.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 3, label: "3", x: 3.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 4, label: "4", x: 4.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 5, label: "5", x: 5.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 6, label: "6", x: 6.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 7, label: "7", x: 7.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 8, label: "8", x: 8.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 9, label: "9", x: 9.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 10, label: "0", x: 10.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 11, label: "-", x: 11.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 12, label: "=", x: 12.0, y: 1.0, w: 1.0 },
    KeyDef { row: 1, col: 13, label: "Bspc", x: 13.0, y: 1.0, w: 2.0 },
    KeyDef { row: 1, col: 14, label: "Home", x: 15.0, y: 1.0, w: 1.0 },
    // Row 2
    KeyDef { row: 2, col: 0, label: "Tab", x: 0.0, y: 2.0, w: 1.5 },
    KeyDef { row: 2, col: 1, label: "Q", x: 1.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 2, label: "W", x: 2.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 3, label: "E", x: 3.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 4, label: "R", x: 4.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 5, label: "T", x: 5.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 6, label: "Y", x: 6.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 7, label: "U", x: 7.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 8, label: "I", x: 8.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 9, label: "O", x: 9.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 10, label: "P", x: 10.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 11, label: "[", x: 11.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 12, label: "]", x: 12.5, y: 2.0, w: 1.0 },
    KeyDef { row: 2, col: 13, label: "\\", x: 13.5, y: 2.0, w: 1.5 },
    KeyDef { row: 2, col: 14, label: "End", x: 15.0, y: 2.0, w: 1.0 },
    // Row 3
    KeyDef { row: 3, col: 0, label: "Caps", x: 0.0, y: 3.0, w: 1.75 },
    KeyDef { row: 3, col: 1, label: "A", x: 1.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 2, label: "S", x: 2.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 3, label: "D", x: 3.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 4, label: "F", x: 4.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 5, label: "G", x: 5.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 6, label: "H", x: 6.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 7, label: "J", x: 7.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 8, label: "K", x: 8.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 9, label: "L", x: 9.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 10, label: ";", x: 10.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 11, label: "'", x: 11.75, y: 3.0, w: 1.0 },
    KeyDef { row: 3, col: 12, label: "Enter", x: 12.75, y: 3.0, w: 2.25 },
    KeyDef { row: 3, col: 13, label: "PgUp", x: 15.0, y: 3.0, w: 1.0 },
    // Row 4
    KeyDef { row: 4, col: 0, label: "LShift", x: 0.0, y: 4.0, w: 2.25 },
    KeyDef { row: 4, col: 1, label: "Z", x: 2.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 2, label: "X", x: 3.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 3, label: "C", x: 4.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 4, label: "V", x: 5.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 5, label: "B", x: 6.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 6, label: "N", x: 7.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 7, label: "M", x: 8.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 8, label: ",", x: 9.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 9, label: ".", x: 10.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 10, label: "/", x: 11.25, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 11, label: "RShift", x: 12.25, y: 4.0, w: 1.75 },
    KeyDef { row: 4, col: 12, label: "Up", x: 14.0, y: 4.0, w: 1.0 },
    KeyDef { row: 4, col: 13, label: "PgDn", x: 15.0, y: 4.0, w: 1.0 },
    // Row 5
    KeyDef { row: 5, col: 0, label: "LCtrl", x: 0.0, y: 5.0, w: 1.25 },
    KeyDef { row: 5, col: 1, label: "Win", x: 1.25, y: 5.0, w: 1.25 },
    KeyDef { row: 5, col: 2, label: "Alt", x: 2.5, y: 5.0, w: 1.25 },
    KeyDef { row: 5, col: 3, label: "Space", x: 3.75, y: 5.0, w: 6.25 },
    KeyDef { row: 5, col: 10, label: "RAlt", x: 10.0, y: 5.0, w: 1.0 },
    KeyDef { row: 5, col: 11, label: "Fn", x: 11.0, y: 5.0, w: 1.0 },
    KeyDef { row: 5, col: 12, label: "Left", x: 13.0, y: 5.0, w: 1.0 },
    KeyDef { row: 5, col: 13, label: "Down", x: 14.0, y: 5.0, w: 1.0 },
    KeyDef { row: 5, col: 14, label: "Right", x: 15.0, y: 5.0, w: 1.0 },
];

pub fn key_name(row: u8, col: u8) -> &'static str {
    TERRA_NOVA_81_LAYOUT
        .iter()
        .find(|k| k.row == row && k.col == col)
        .map(|k| k.label)
        .unwrap_or("?")
}

pub fn fn_shortcut_info(row: u8, col: u8) -> Option<([u8; 3], &'static str)> {
    match (row, col) {
        (0, 0) => Some(([20, 232, 90], "Fn + Esc (hold): Live Battery % Bar (1-0)")),
        (0, 1) => Some(([40, 220, 255], "Fn + F1: Screen Brightness Down")),
        (0, 2) => Some(([40, 220, 255], "Fn + F2: Screen Brightness Up")),
        (0, 4) => Some(([255, 45, 70], "Fn + F4: Record Dynamic Macro 1 (RAM)")),
        (0, 5) => Some(([50, 255, 140], "Fn + F5: Play Dynamic Macro 1 (RAM)")),
        (0, 6) => Some(([255, 175, 35], "Fn + F6: Stop Dynamic Macro Recording")),
        (0, 7) => Some(([40, 220, 255], "Fn + F7: Media Previous")),
        (0, 8) => Some(([40, 220, 255], "Fn + F8: Media Play / Pause")),
        (0, 9) => Some(([40, 220, 255], "Fn + F9: Media Next")),
        (0, 10) => Some(([40, 220, 255], "Fn + F10: Mute")),
        (0, 11) => Some(([40, 220, 255], "Fn + F11: Volume Down")),
        (0, 12) => Some(([40, 220, 255], "Fn + F12: Volume Up")),
        (0, 13) => Some(([255, 36, 36], "Fn + Del (hold 3.0 s): Factory EEPROM Reset (EE_CLR)")),
        (1, 1) => Some(([40, 123, 255], "Fn + 1: Bluetooth 1 (hold 3 s pair)")),
        (1, 2) => Some(([40, 123, 255], "Fn + 2: Bluetooth 2 (hold 3 s pair)")),
        (1, 3) => Some(([40, 123, 255], "Fn + 3: Bluetooth 3 (hold 3 s pair)")),
        (1, 4) => Some(([0, 220, 70], "Fn + 4: 2.4 GHz Dongle (hold 3 s pair)")),
        (1, 5) => Some(([226, 240, 255], "Fn + 5: Wired USB Mode")),
        (1, 6) => Some(([40, 123, 255], "Fn + 6: Bluetooth 4 (hold 3 s pair)")),
        (1, 7) => Some(([40, 123, 255], "Fn + 7: Bluetooth 5 (hold 3 s pair)")),
        (1, 13) => Some(([255, 36, 36], "Fn + Backspace (hold 1.5 s): Enter WB32 DFU Bootloader")),
        (1, 14) => Some(([220, 70, 255], "Fn + Home: Soft RGB Off (keeps indicators alive)")),
        (2, 0) => Some(([40, 235, 255], "Fn + Tab (hold): Live Typing WPM Bar (1-0)")),
        (2, 1) => Some(([40, 220, 140], "Fn + Q: Repeat Key (QK_REP)")),
        (2, 2) => Some(([40, 220, 140], "Fn + W: Alternate Repeat Key (QK_AREP)")),
        (2, 4) => Some(([80, 195, 255], "Fn + R: Toggle Gentle Rain in Seascape")),
        (2, 10) => Some(([40, 220, 140], "Fn + P: Print Screen")),
        (2, 11) => Some(([40, 220, 140], "Fn + [: Scroll Lock")),
        (2, 12) => Some(([40, 220, 140], "Fn + ]: Pause")),
        (2, 14) => Some(([220, 70, 255], "Fn + End: Next RGB Mode (RAM)")),
        (3, 0) => Some(([40, 220, 140], "Fn + Caps: Caps Word Toggle")),
        (3, 2) => Some(([0, 255, 140], "Fn + S: Hardware Safe Mode (persisted USB write-lock)")),
        (3, 7) => Some(([255, 165, 40], "Fn + J: Cycle Seascape Theme (Sunset/Night/Dawn/Custom)")),
        (3, 8) => Some(([220, 70, 255], "Fn + K: Activate Kanagawa Seascape Shader")),
        (3, 9) => Some(([130, 215, 255], "Fn + L: Layer Lock (60 s auto-unlock)")),
        (3, 13) => Some(([220, 70, 255], "Fn + PgUp: Previous RGB Mode")),
        (4, 1) => Some(([0, 235, 255], "Fn + Z: Cycle A+D 3-Mode SOCD (Game Mode only)")),
        (4, 2) => Some(([0, 235, 255], "Fn + X: Cycle W+S 3-Mode SOCD (Game Mode only)")),
        (4, 3) => Some(([180, 130, 50], "Fn + C: Toggle Debounce (Asym Moonstone / Sym Eager)")),
        (4, 4) => Some(([220, 168, 50], "Fn + V: Cycle Debounce Window (5 / 3 / 8 ms)")),
        (4, 7) => Some(([240, 220, 158], "Fn + M: Toggle Windows / macOS Base Layer")),
        (4, 12) => Some(([220, 70, 255], "Fn + Up: RGB Brightness Up")),
        (5, 1) => Some(([255, 150, 20], "Fn + Win: Toggle GUI/Win Lock")),
        (5, 12) => Some(([220, 70, 255], "Fn + Left: RGB Speed Down")),
        (5, 13) => Some(([220, 70, 255], "Fn + Down: RGB Brightness Down")),
        (5, 14) => Some(([220, 70, 255], "Fn + Right: RGB Speed Up")),
        _ => None,
    }
}
