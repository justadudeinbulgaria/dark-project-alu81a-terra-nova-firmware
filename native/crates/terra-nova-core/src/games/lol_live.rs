// SPDX-License-Identifier: GPL-2.0-or-later
//! League of Legends Live Client Data API (127.0.0.1:2999) parser.

use serde_json::Value;

use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle};

pub struct LolLiveTracker {
    last_event_id: i64,
}

impl LolLiveTracker {
    pub fn new() -> Self {
        Self { last_event_id: -1 }
    }

    pub fn update(&mut self, payload: &Value) -> Option<OsdBarRequest> {
        let active = payload.get("activePlayer")?;
        let me = active
            .get("summonerName")
            .and_then(|v| v.as_str())
            .unwrap_or("");

        let mut got_kill = false;
        if let Some(events) = payload
            .get("events")
            .and_then(|e| e.get("Events"))
            .and_then(|v| v.as_array())
        {
            for ev in events {
                let id = ev.get("EventID").and_then(|v| v.as_i64()).unwrap_or(-1);
                if id <= self.last_event_id {
                    continue;
                }
                self.last_event_id = id;
                let name = ev.get("EventName").and_then(|v| v.as_str()).unwrap_or("");
                let killer = ev.get("KillerName").and_then(|v| v.as_str()).unwrap_or("");
                if (name == "ChampionKill" || name == "Multikill") && !me.is_empty() && killer == me
                {
                    got_kill = true;
                }
            }
        }
        if got_kill {
            return Some(OsdBarRequest {
                style: OsdStyle::EdgeFlash,
                row_sel: OsdRow::Edges,
                level: 100,
                rgb: [255, 200, 40],
                dur_100ms: 6,
                trough: false,
                fade: true,
            });
        }

        let stats = active.get("championStats")?;
        let cur = stats.get("currentHealth").and_then(|v| v.as_f64()).unwrap_or(0.0);
        let max = stats.get("maxHealth").and_then(|v| v.as_f64()).unwrap_or(1.0).max(1.0);
        let pct = ((cur / max) * 100.0).clamp(0.0, 100.0).round() as u8;

        if pct > 0 && pct <= 25 {
            return Some(OsdBarRequest {
                style: OsdStyle::Pulse,
                row_sel: OsdRow::Numbers,
                level: pct,
                rgb: [255, 35, 45],
                dur_100ms: 12,
                trough: true,
                fade: true,
            });
        }
        Some(OsdBarRequest {
            style: OsdStyle::Bar,
            row_sel: OsdRow::Numbers,
            level: pct,
            rgb: [36, 225, 145],
            dur_100ms: 15,
            trough: true,
            fade: false,
        })
    }
}

impl Default for LolLiveTracker {
    fn default() -> Self {
        Self::new()
    }
}
