// SPDX-License-Identifier: GPL-2.0-or-later
//! Counter-Strike 2 Game State Integration (GSI) parser & Standard-Mode OSD mirror.

use serde_json::Value;

use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle, TacticalState};

pub const CS2_GSI_CFG_TEMPLATE: &str = r#""Terra Nova Kanagawa Tactical GSI"
{
    "uri" "http://127.0.0.1:PORT_PLACEHOLDER"
    "timeout" "5.0"
    "buffer" "0.05"
    "throttle" "0.1"
    "heartbeat" "15.0"
    "data"
    {
        "round"          "1"
        "player_state"   "1"
        "player_weapons" "1"
    }
}
"#;

fn weapon_type_to_slot(wtype: &str) -> u8 {
    match wtype.trim().to_ascii_lowercase().as_str() {
        "rifle" | "sniperrifle" | "submachine gun" | "shotgun" | "machine gun" => 1,
        "pistol" => 2,
        "knife" => 3,
        "grenade" => 4,
        "c4" => 5,
        _ => 0,
    }
}

pub struct Cs2GsiTracker {
    c4_duration_s: f64,
    bomb_planted_at: Option<f64>,
    last_round_kills: u64,
}

impl Cs2GsiTracker {
    pub fn new(c4_duration_s: f64) -> Self {
        Self {
            c4_duration_s,
            bomb_planted_at: None,
            last_round_kills: 0,
        }
    }

    pub fn update(&mut self, payload: &Value, now_s: f64) -> TacticalState {
        let mut slot = 0u8;
        let mut ammo_low = false;

        if let Some(weapons) = payload
            .get("player")
            .and_then(|p| p.get("weapons"))
            .and_then(|w| w.as_object())
        {
            for w in weapons.values() {
                if w.get("state").and_then(|s| s.as_str()) == Some("active") {
                    if let Some(wt) = w.get("type").and_then(|t| t.as_str()) {
                        slot = weapon_type_to_slot(wt);
                    }
                    let clip = w.get("ammo_clip").and_then(|v| v.as_f64());
                    let clip_max = w.get("ammo_clip_max").and_then(|v| v.as_f64());
                    if let (Some(c), Some(m)) = (clip, clip_max) {
                        if m > 0.0 {
                            ammo_low = (c * 4.0) < m;
                        }
                    }
                    break;
                }
            }
        }

        let pstate = payload.get("player").and_then(|p| p.get("state"));
        let hp_pct = pstate
            .and_then(|s| s.get("health"))
            .and_then(|v| v.as_u64())
            .map(|h| h.min(100) as u8)
            .unwrap_or(0);
        let flash_lvl = pstate
            .and_then(|s| s.get("flashed"))
            .and_then(|v| v.as_u64())
            .map(|f| f.min(255) as u8)
            .unwrap_or(0);
        let defuse_kit = pstate
            .and_then(|s| s.get("defusekit"))
            .and_then(|v| v.as_bool())
            .unwrap_or(false);
        let round_kills = pstate
            .and_then(|s| s.get("round_kills"))
            .and_then(|v| v.as_u64())
            .unwrap_or(self.last_round_kills);
        let kill_pulse = round_kills > self.last_round_kills;
        self.last_round_kills = round_kills;

        let round = payload.get("round");
        let bomb = round.and_then(|r| r.get("bomb")).and_then(|b| b.as_str());
        let phase = round.and_then(|r| r.get("phase")).and_then(|p| p.as_str());

        let c4_leds = if bomb == Some("planted") {
            let planted_at = *self.bomb_planted_at.get_or_insert(now_s);
            let rem = (self.c4_duration_s - (now_s - planted_at)).max(0.0);
            if rem <= 0.0 {
                self.bomb_planted_at = None;
                0
            } else {
                ((rem / self.c4_duration_s) * 12.0).ceil().clamp(1.0, 12.0) as u8
            }
        } else {
            if matches!(bomb, Some("defused" | "exploded")) || matches!(phase, Some("freezetime" | "over")) {
                self.bomb_planted_at = None;
            }
            0
        };

        TacticalState {
            active: true,
            slot,
            c4_leds,
            ammo_low,
            hp_pct,
            flash_lvl,
            defuse_kit,
            kill_pulse,
        }
    }

    /// Optional Standard-Mode OSD mirror (never touches SOCD, strictly visual feedback via 0xFC 0x0D).
    pub fn standard_mode_osd(&self, st: &TacticalState) -> Option<OsdBarRequest> {
        if st.kill_pulse {
            return Some(OsdBarRequest {
                style: OsdStyle::EdgeFlash,
                row_sel: OsdRow::Edges,
                level: 100,
                rgb: [20, 255, 120],
                dur_100ms: 5,
                trough: false,
                fade: true,
            });
        }
        if st.c4_leds > 0 {
            let pct = ((st.c4_leds as u16 * 100) / 12) as u8;
            let danger = st.c4_leds <= if st.defuse_kit { 2 } else { 3 };
            return Some(OsdBarRequest {
                style: if danger { OsdStyle::Pulse } else { OsdStyle::Bar },
                row_sel: OsdRow::Fn,
                level: pct,
                rgb: if danger { [255, 30, 30] } else { [255, 165, 25] },
                dur_100ms: 12,
                trough: true,
                fade: false,
            });
        }
        if st.hp_pct > 0 && st.hp_pct <= 25 {
            return Some(OsdBarRequest {
                style: OsdStyle::Pulse,
                row_sel: OsdRow::Numbers,
                level: st.hp_pct,
                rgb: [255, 35, 45],
                dur_100ms: 10,
                trough: true,
                fade: true,
            });
        }
        None
    }
}
