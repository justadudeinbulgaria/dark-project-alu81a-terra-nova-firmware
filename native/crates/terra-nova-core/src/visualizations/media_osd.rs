// SPDX-License-Identifier: GPL-2.0-or-later
//! OS media track-change OSD flash helper (Windows SMTC, Linux MPRIS2).

use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle};

pub fn media_change_osd_request() -> OsdBarRequest {
    OsdBarRequest {
        style: OsdStyle::EdgeFlash,
        row_sel: OsdRow::Edges,
        level: 100,
        rgb: [56, 215, 255],
        dur_100ms: 5,
        trough: false,
        fade: true,
    }
}
