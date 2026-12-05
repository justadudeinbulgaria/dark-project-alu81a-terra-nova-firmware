// SPDX-License-Identifier: GPL-2.0-or-later
//! Lightweight CPU / RAM utilization meter (sysinfo) -> F1-F12 ambient OSD bar.

use sysinfo::System;

use crate::config::MetricsKind;
use crate::protocol::{OsdBarRequest, OsdRow, OsdStyle};

pub struct MetricsSampler {
    sys: System,
}

impl MetricsSampler {
    pub fn new() -> Self {
        let mut sys = System::new();
        sys.refresh_cpu_usage();
        sys.refresh_memory();
        Self { sys }
    }

    pub fn sample_osd(&mut self, kind: MetricsKind) -> OsdBarRequest {
        let pct = match kind {
            MetricsKind::Cpu => {
                self.sys.refresh_cpu_usage();
                self.sys.global_cpu_usage().clamp(0.0, 100.0).round() as u8
            }
            MetricsKind::Ram => {
                self.sys.refresh_memory();
                let total = self.sys.total_memory().max(1);
                let used = self.sys.used_memory();
                ((used as f64 / total as f64) * 100.0).clamp(0.0, 100.0).round() as u8
            }
        };
        let rgb = if pct >= 80 {
            [245, 55, 65]
        } else if pct >= 55 {
            [245, 175, 35]
        } else {
            [56, 189, 248]
        };
        OsdBarRequest {
            style: OsdStyle::Bar,
            row_sel: OsdRow::Fn,
            level: pct,
            rgb,
            dur_100ms: 20,
            trough: true,
            fade: false,
        }
    }
}

impl Default for MetricsSampler {
    fn default() -> Self {
        Self::new()
    }
}
