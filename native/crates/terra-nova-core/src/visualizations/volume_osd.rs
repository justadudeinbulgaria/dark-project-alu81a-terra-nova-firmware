// SPDX-License-Identifier: GPL-2.0-or-later
//! System volume & mute OSD helper (maps VolumeState -> 0xFC 0x0D hardware bar on 1-0).

use crate::platform::VolumeState;
use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle};

pub fn volume_to_osd_request(vol: VolumeState) -> OsdBarRequest {
    if vol.muted {
        OsdBarRequest {
            style: OsdStyle::Pulse,
            row_sel: OsdRow::Numbers,
            level: vol.pct.max(10),
            rgb: [255, 45, 55],
            dur_100ms: 15,
            trough: true,
            fade: true,
        }
    } else {
        // Smooth cyan -> emerald -> gold gradient by level
        let rgb = if vol.pct >= 85 {
            [250, 185, 35]
        } else if vol.pct >= 50 {
            [24, 225, 165]
        } else {
            [56, 189, 248]
        };
        OsdBarRequest {
            style: OsdStyle::Bar,
            row_sel: OsdRow::Numbers,
            level: vol.pct,
            rgb,
            dur_100ms: 15,
            trough: true,
            fade: true,
        }
    }
}
