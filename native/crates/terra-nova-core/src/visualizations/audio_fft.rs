// SPDX-License-Identifier: GPL-2.0-or-later
//! Real-time 256-point FFT bass/beat & 32-band visualizer engine (rustfft).

use std::f32::consts::PI;
use std::sync::Arc;
use std::time::Instant;

use rustfft::{num_complex::Complex, Fft, FftPlanner};
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct FftSnapshot {
    pub active: bool,
    pub source: String,
    pub energy: u8,
    pub beat: bool,
    pub col_hint: u8,
    pub bands: [u8; 32],
    pub hz: u8,
    pub status_note: String,
}

impl Default for FftSnapshot {
    fn default() -> Self {
        Self {
            active: false,
            source: "system_loopback".into(),
            energy: 0,
            beat: false,
            col_hint: 0xFF,
            bands: [0u8; 32],
            hz: 0,
            status_note: "Idle".into(),
        }
    }
}

#[derive(Debug, Clone, Copy)]
pub struct FftFrame {
    pub energy: u8,
    pub beat: bool,
    pub col_hint: u8,
    pub bands: [u8; 32],
}

pub struct FftAnalyzer {
    fft: Arc<dyn Fft<f32>>,
    window: [f32; 256],
    buf: [Complex<f32>; 256],
    smooth_bands: [f32; 32],
    energy_avg: f32,
    last_beat: Option<Instant>,
}

impl FftAnalyzer {
    pub fn new() -> Self {
        let mut planner = FftPlanner::<f32>::new();
        let fft = planner.plan_fft_forward(256);
        let mut window = [0.0f32; 256];
        for (i, w) in window.iter_mut().enumerate() {
            *w = 0.5 * (1.0 - (2.0 * PI * (i as f32) / 255.0).cos());
        }
        Self {
            fft,
            window,
            buf: [Complex::new(0.0, 0.0); 256],
            smooth_bands: [0.0; 32],
            energy_avg: 0.0,
            last_beat: None,
        }
    }

    pub fn process_block(&mut self, samples: &[f32], _sample_rate: u32, sensitivity: f32) -> FftFrame {
        let sens = sensitivity.clamp(0.4, 3.0);
        for i in 0..256 {
            let s = samples.get(i).copied().unwrap_or(0.0);
            self.buf[i] = Complex::new(s * self.window[i], 0.0);
        }
        self.fft.process(&mut self.buf);

        // Bins 1..=32 cover ~187 Hz..6 kHz at 48 kHz; scale magnitude into 0..255
        let mut bands = [0u8; 32];
        let mut bass_sum = 0.0f32;
        let mut peak_bin = 0usize;
        let mut peak_val = 0.0f32;

        for b in 0..32 {
            let mag = (self.buf[b + 1].norm() / 24.0) * 255.0 * sens;
            let clamped = mag.clamp(0.0, 255.0);
            self.smooth_bands[b] = self.smooth_bands[b] * 0.45 + clamped * 0.55;
            bands[b] = self.smooth_bands[b].round().clamp(0.0, 255.0) as u8;
            if b < 4 {
                bass_sum += clamped;
            }
            if b < 30 && clamped > peak_val {
                peak_val = clamped;
                peak_bin = b;
            }
        }

        let raw_bass = (bass_sum / 4.0).clamp(0.0, 255.0);
        let now = Instant::now();
        let cooldown_ok = self
            .last_beat
            .map(|t| now.duration_since(t).as_millis() >= 180)
            .unwrap_or(true);
        let beat = raw_bass > (self.energy_avg * 1.35).max(38.0) && cooldown_ok;
        if beat {
            self.last_beat = Some(now);
        }
        self.energy_avg = self.energy_avg * 0.88 + raw_bass * 0.12;

        let col_hint = if peak_val > 12.0 {
            ((peak_bin * 15) / 30).min(14) as u8
        } else {
            0xFF
        };

        FftFrame {
            energy: raw_bass.round().clamp(0.0, 255.0) as u8,
            beat,
            col_hint,
            bands,
        }
    }
}

impl Default for FftAnalyzer {
    fn default() -> Self {
        Self::new()
    }
}
