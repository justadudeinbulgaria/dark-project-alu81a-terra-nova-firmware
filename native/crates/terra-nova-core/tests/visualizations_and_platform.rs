// SPDX-License-Identifier: GPL-2.0-or-later
use std::f32::consts::PI;
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::time::Duration;

use terra_nova_core::config::AppConfig;
use terra_nova_core::hid_actor::{HidActorConfig, HidHandle, HidTransport};
use terra_nova_core::platform::{get_system_volume, list_audio_sources};
use terra_nova_core::protocol::*;
use terra_nova_core::visualizations::audio_fft::FftAnalyzer;
use terra_nova_core::visualizations::{AudioRetryBackoff, VisualizationArbiter, VisualizationEngine, VizPriority};

#[test]
fn arbiter_enforces_priority_preemption_and_expiry() {
    let mut arb = VisualizationArbiter::new();

    // P4 CPU ambient allowed when idle
    assert!(arb.try_acquire(VizPriority::Ambient, Duration::from_millis(500)));
    // P1 Volume immediately preempts P4 CPU
    assert!(arb.try_acquire(VizPriority::Volume, Duration::from_millis(120)));
    // While P1 Volume is active, P3 Audio VU & P4 CPU are blocked
    assert!(!arb.try_acquire(VizPriority::Audio, Duration::from_millis(80)));
    assert!(!arb.try_acquire(VizPriority::Ambient, Duration::from_millis(500)));
    // Another P1 Volume update IS allowed (same priority refreshes hold)
    assert!(arb.try_acquire(VizPriority::Volume, Duration::from_millis(50)));

    std::thread::sleep(Duration::from_millis(70));
    // After expiry, P3 Audio can acquire again
    assert!(arb.try_acquire(VizPriority::Audio, Duration::from_millis(80)));
}

#[test]
fn fft_analyzer_detects_bass_sine_and_stays_zero_on_silence() {
    let mut fft = FftAnalyzer::new();
    let silence = vec![0.0f32; 256];
    let s = fft.process_block(&silence, 48_000, 1.2);
    assert_eq!(s.energy, 0);
    assert!(!s.beat);

    // 180 Hz sub-bass/bass sine burst after quiet baseline triggers strong energy & beat
    let sine: Vec<f32> = (0..256)
        .map(|i| (2.0 * PI * 180.0 * (i as f32) / 48_000.0).sin() * 0.85)
        .collect();
    let hit = fft.process_block(&sine, 48_000, 1.5);
    assert!(hit.energy > 80, "expected strong bass energy, got {}", hit.energy);
    assert!(hit.beat, "expected beat hit on sudden bass burst");
}

struct RecordingTransport {
    present: Arc<AtomicBool>,
    safe_mode: Arc<AtomicBool>,
    opened: bool,
    sent_cmds: Arc<Mutex<Vec<u8>>>,
}

impl HidTransport for RecordingTransport {
    fn is_device_present(&mut self) -> bool {
        self.present.load(Ordering::SeqCst)
    }
    fn open(&mut self) -> Result<(), String> {
        self.opened = true;
        Ok(())
    }
    fn close(&mut self) {
        self.opened = false;
    }
    fn is_open(&self) -> bool {
        self.opened
    }
    fn exchange(&mut self, packet: &[u8; 32]) -> Result<[u8; 32], String> {
        self.sent_cmds.lock().unwrap().push(packet[1]);
        let mut out = [0u8; 32];
        out[0] = packet[0];
        out[1] = packet[1];
        if packet[1] == CMD_GET_STATUS {
            out[5] = 90;
            out[15] = 1;
            out[20] = 5;
            out[21] = u8::from(self.safe_mode.load(Ordering::SeqCst));
        } else if self.safe_mode.load(Ordering::SeqCst) {
            out[0] = 0xFF;
        } else {
            out[2] = 1;
        }
        Ok(out)
    }
}

#[test]
fn visualization_engine_suppresses_writes_in_safe_mode_and_dormant() {
    let present = Arc::new(AtomicBool::new(true));
    let safe_mode = Arc::new(AtomicBool::new(false));
    let sent_cmds = Arc::new(Mutex::new(Vec::new()));

    let hid = HidHandle::spawn_with_transport(
        RecordingTransport {
            present: present.clone(),
            safe_mode: safe_mode.clone(),
            opened: false,
            sent_cmds: sent_cmds.clone(),
        },
        HidActorConfig {
            dormant_poll_ms: 20,
            active_idle_poll_ms: 25,
            active_ui_poll_ms: 20,
        },
        Box::new(|_| {}),
    );

    for _ in 0..30 {
        if hid.latest_status().is_some() {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }

    let mut cfg = AppConfig::default();
    cfg.volume_osd_enabled = false;
    cfg.media_osd_enabled = false;
    let engine = VisualizationEngine::new(hid.clone(), cfg);

    // 1. Active + unlocked -> OSD sends 0x0D
    let req = OsdBarRequest {
        style: OsdStyle::Bar,
        row_sel: OsdRow::Numbers,
        level: 70,
        rgb: [56, 189, 248],
        dur_100ms: 10,
        trough: true,
        fade: true,
    };
    assert!(engine.submit_osd(VizPriority::Volume, req, Duration::from_millis(150)));
    assert!(sent_cmds.lock().unwrap().contains(&CMD_SET_OSD_BAR));

    // 2. Dormant -> suppresses writes immediately without sending 0x0D
    engine.set_dormant(true);
    sent_cmds.lock().unwrap().clear();
    assert!(!engine.submit_osd(VizPriority::Volume, req, Duration::from_millis(150)));
    assert!(!sent_cmds.lock().unwrap().contains(&CMD_SET_OSD_BAR));

    // 3. Safe Mode active -> suppresses visualization writes cleanly
    engine.set_dormant(false);
    safe_mode.store(true, Ordering::SeqCst);
    std::thread::sleep(Duration::from_millis(45));
    sent_cmds.lock().unwrap().clear();
    assert!(!engine.submit_osd(VizPriority::Event, req, Duration::from_millis(150)));
    assert!(!sent_cmds.lock().unwrap().contains(&CMD_SET_OSD_BAR));

    engine.shutdown();
    hid.shutdown();
}

#[test]
fn platform_audio_sources_and_volume_smoke() {
    let sources = list_audio_sources();
    assert!(sources.iter().any(|s| s.id == "system_loopback"));
    let _vol = get_system_volume();
}

#[test]
fn audio_retry_backoff_prevents_tight_spin() {
    let mut gate = AudioRetryBackoff::new(Duration::from_millis(80));
    assert!(gate.should_attempt("system_loopback"));
    gate.record_failure("system_loopback");
    // Same source immediately after failure must NOT retry in tight 75ms loop
    assert!(!gate.should_attempt("system_loopback"));
    // Switching to a different source immediately allows attempt
    assert!(gate.should_attempt("input:BlackHole 2ch"));
    gate.record_failure("input:BlackHole 2ch");
    assert!(!gate.should_attempt("input:BlackHole 2ch"));
    // Reset (toggling audio off->on) clears backoff immediately
    gate.reset();
    assert!(gate.should_attempt("input:BlackHole 2ch"));
}
