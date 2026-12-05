// SPDX-License-Identifier: GPL-2.0-or-later
//! Dota 2 Game State Integration (GSI) parser -> Hardware OSD bar & kill edge flashes.

use serde_json::Value;

use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle};

pub const DOTA2_GSI_CFG_TEMPLATE: &str = r#""Terra Nova Dota 2 GSI"
{
    "uri" "http://127.0.0.1:PORT_PLACEHOLDER"
    "timeout" "5.0"
    "buffer" "0.1"
    "throttle" "0.1"
    "heartbeat" "15.0"
    "data"
    {
        "provider" "1"
        "map"      "1"
        "player"   "1"
        "hero"     "1"
    }
}
"#;

pub struct Dota2GsiTracker {
    last_kills: Option<u64>,
}

impl Dota2GsiTracker {
    pub fn new() -> Self {
        Self { last_kills: None }
    }

    pub fn update(&mut self, payload: &Value) -> Option<OsdBarRequest> {
        let kills = payload
            .get("player")
            .and_then(|p| p.get("kills"))
            .and_then(|v| v.as_u64());
        if let Some(k) = kills {
            let prev = self.last_kills.replace(k);
            if let Some(pk) = prev {
                if k > pk {
                    return Some(OsdBarRequest {
                        style: OsdStyle::EdgeFlash,
                        row_sel: OsdRow::Edges,
                        level: 100,
                        rgb: [30, 255, 130],
                        dur_100ms: 6,
                        trough: false,
                        fade: true,
                    });
                }
            }
        }

        let hero = payload.get("hero")?;
        let alive = hero.get("alive").and_then(|v| v.as_bool()).unwrap_or(true);
        let hp = hero
            .get("health_percent")
            .and_then(|v| v.as_u64())
            .map(|h| h.min(100) as u8)
            .unwrap_or(0);

        if !alive {
            return Some(OsdBarRequest {
                style: OsdStyle::Pulse,
                row_sel: OsdRow::Fn,
                level: 100,
                rgb: [190, 25, 45],
                dur_100ms: 15,
                trough: false,
                fade: true,
            });
        }
        if hp > 0 && hp <= 25 {
            return Some(OsdBarRequest {
                style: OsdStyle::Pulse,
                row_sel: OsdRow::Numbers,
                level: hp,
                rgb: [255, 35, 45],
                dur_100ms: 12,
                trough: true,
                fade: true,
            });
        }
        Some(OsdBarRequest {
            style: OsdStyle::Bar,
            row_sel: OsdRow::Numbers,
            level: hp,
            rgb: if hp >= 60 { [32, 235, 135] } else { [250, 185, 35] },
            dur_100ms: 12,
            trough: true,
            fade: false,
        })
    }
}

impl Default for Dota2GsiTracker {
    fn default() -> Self {
        Self::new()
    }
}
