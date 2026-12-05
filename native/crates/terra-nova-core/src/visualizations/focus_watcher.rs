// SPDX-License-Identifier: GPL-2.0-or-later
//! Active foreground-app layer matching & focus-switch edge flash helper.

use std::collections::BTreeMap;

use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle};

pub fn match_app_layer(app_name: Option<&str>, rules: &BTreeMap<String, u8>) -> Option<u8> {
    let low = app_name?.trim().to_ascii_lowercase();
    if low.is_empty() {
        return None;
    }
    for (pat, &layer) in rules {
        if pat.trim().to_ascii_lowercase() == low {
            return Some(layer);
        }
    }
    None
}

pub fn focus_flash_osd_request() -> OsdBarRequest {
    OsdBarRequest {
        style: OsdStyle::EdgeFlash,
        row_sel: OsdRow::Edges,
        level: 100,
        rgb: [130, 195, 255],
        dur_100ms: 4,
        trough: false,
        fade: true,
    }
}
