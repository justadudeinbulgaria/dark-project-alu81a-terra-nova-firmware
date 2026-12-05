// SPDX-License-Identifier: GPL-2.0-or-later
//! Standard-Mode Visualization Orchestrator & Priority Arbiter.
//!
//! Priority order (lower number = higher priority):
//!   1. Volume / Mute OSD (1-0 smooth bar or crimson mute pulse)
//!   2. Game Events / External API / Media Track-Change flashes
//!   3. Audio-Reactive Engine (Seascape ripples 0x0C or Hardware VU 0x0D)
//!   4. Ambient System Metrics Bar (CPU/RAM on F1-F12)
//!
//! Entering Dormant immediately tears down all audio streams & pauses all polling loops
//! so disconnected background usage drops to ~0.0% CPU.

pub mod audio_fft;
pub mod focus_watcher;
pub mod media_osd;
pub mod system_metrics;
pub mod volume_osd;

use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

use chrono::Timelike;

use crate::config::{AppConfig, AudioVizMode};
use crate::hid_actor::{ConnectionState, HidCommand, HidHandle};
use crate::platform::{
    get_foreground_app, get_system_volume, os_media_session_title, start_system_audio_capture,
    AudioCaptureGuard, VolumeState,
};
use crate::protocol::{theme_for_hour, OsdBarRequest, OsdRow, OsdStyle};

use audio_fft::{FftAnalyzer, FftSnapshot};
use focus_watcher::{focus_flash_osd_request, match_app_layer};
use media_osd::media_change_osd_request;
use system_metrics::MetricsSampler;
use volume_osd::volume_to_osd_request;

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub enum VizPriority {
    Volume = 1,
    Event = 2,
    Audio = 3,
    Ambient = 4,
}

#[derive(Debug)]
pub struct VisualizationArbiter {
    active_priority: Option<VizPriority>,
    expires_at: Option<Instant>,
}

impl VisualizationArbiter {
    pub fn new() -> Self {
        Self {
            active_priority: None,
            expires_at: None,
        }
    }

    pub fn try_acquire(&mut self, prio: VizPriority, hold: Duration) -> bool {
        let now = Instant::now();
        if let (Some(cur_p), Some(exp)) = (self.active_priority, self.expires_at) {
            if now < exp && prio > cur_p {
                return false;
            }
        }
        self.active_priority = Some(prio);
        self.expires_at = Some(now + hold);
        true
    }

    pub fn clear(&mut self) {
        self.active_priority = None;
        self.expires_at = None;
    }
}

impl Default for VisualizationArbiter {
    fn default() -> Self {
        Self::new()
    }
}

/// Prevents tight 75 ms retry spinning when an OS audio device fails to open (e.g. declined macOS TCC).
#[derive(Debug)]
pub struct AudioRetryBackoff {
    cooldown: Duration,
    failed_source: Option<String>,
    failed_at: Option<Instant>,
}

impl AudioRetryBackoff {
    pub fn new(cooldown: Duration) -> Self {
        Self {
            cooldown,
            failed_source: None,
            failed_at: None,
        }
    }

    pub fn should_attempt(&self, source_id: &str) -> bool {
        match (&self.failed_source, self.failed_at) {
            (Some(prev), Some(at)) if prev == source_id => at.elapsed() >= self.cooldown,
            _ => true,
        }
    }

    pub fn record_failure(&mut self, source_id: &str) {
        self.failed_source = Some(source_id.to_string());
        self.failed_at = Some(Instant::now());
    }

    pub fn reset(&mut self) {
        self.failed_source = None;
        self.failed_at = None;
    }
}

struct SharedViz {
    hid: HidHandle,
    cfg: Mutex<AppConfig>,
    arbiter: Mutex<VisualizationArbiter>,
    dormant: AtomicBool,
    stop: AtomicBool,
    fft_snap: Mutex<FftSnapshot>,
    on_app_change: Mutex<Option<Box<dyn Fn(Option<&str>) + Send + Sync>>>,
}

pub struct VisualizationEngine {
    shared: Arc<SharedViz>,
    worker: Mutex<Option<JoinHandle<()>>>,
}

impl VisualizationEngine {
    pub fn new(hid: HidHandle, cfg: AppConfig) -> Self {
        let is_dormant = hid.connection_state() != ConnectionState::Active;
        let shared = Arc::new(SharedViz {
            hid,
            cfg: Mutex::new(cfg),
            arbiter: Mutex::new(VisualizationArbiter::new()),
            dormant: AtomicBool::new(is_dormant),
            stop: AtomicBool::new(false),
            fft_snap: Mutex::new(FftSnapshot::default()),
            on_app_change: Mutex::new(None),
        });

        let sc = shared.clone();
        let jh = thread::Builder::new()
            .name("terra-nova-viz".into())
            .spawn(move || viz_worker_loop(sc))
            .expect("spawn viz worker");

        Self {
            shared,
            worker: Mutex::new(Some(jh)),
        }
    }

    pub fn set_app_change_callback(&self, cb: Box<dyn Fn(Option<&str>) + Send + Sync>) {
        if let Ok(mut g) = self.shared.on_app_change.lock() {
            *g = Some(cb);
        }
    }

    pub fn set_dormant(&self, dormant: bool) {
        self.shared.dormant.store(dormant, Ordering::SeqCst);
        if dormant {
            if let Ok(mut arb) = self.shared.arbiter.lock() {
                arb.clear();
            }
            if let Ok(mut f) = self.shared.fft_snap.lock() {
                f.active = false;
                f.energy = 0;
                f.beat = false;
                f.bands = [0; 32];
                f.hz = 0;
                f.status_note = "Dormant (No Keyboard)".into();
            }
        }
    }

    pub fn is_dormant(&self) -> bool {
        self.shared.dormant.load(Ordering::SeqCst)
    }

    pub fn apply_config(&self, cfg: AppConfig) {
        if let Ok(mut g) = self.shared.cfg.lock() {
            *g = cfg;
        }
    }

    pub fn config(&self) -> AppConfig {
        self.shared
            .cfg
            .lock()
            .map(|g| g.clone())
            .unwrap_or_default()
    }

    pub fn fft_snapshot(&self) -> FftSnapshot {
        self.shared
            .fft_snap
            .lock()
            .map(|g| g.clone())
            .unwrap_or_default()
    }

    pub fn submit_osd(&self, prio: VizPriority, req: OsdBarRequest, hold: Duration) -> bool {
        submit_osd_inner(&self.shared, prio, req, hold)
    }

    pub fn clear_arbiter(&self) {
        if let Ok(mut arb) = self.shared.arbiter.lock() {
            arb.clear();
        }
    }

    pub fn shutdown(&self) {
        self.shared.stop.store(true, Ordering::SeqCst);
        if let Ok(mut g) = self.worker.lock() {
            if let Some(jh) = g.take() {
                let _ = jh.join();
            }
        }
    }
}

fn submit_osd_inner(
    shared: &Arc<SharedViz>,
    prio: VizPriority,
    req: OsdBarRequest,
    hold: Duration,
) -> bool {
    if shared.dormant.load(Ordering::SeqCst) {
        return false;
    }
    if shared.hid.connection_state() != ConnectionState::Active || shared.hid.is_safe_mode() {
        return false;
    }
    if let Ok(mut arb) = shared.arbiter.lock() {
        if !arb.try_acquire(prio, hold) {
            return false;
        }
    }
    shared.hid.send_command(HidCommand::SetOsdBar(req)).is_ok()
}

fn viz_worker_loop(shared: Arc<SharedViz>) {
    let mut last_vol: Option<VolumeState> = None;
    let mut last_media: Option<String> = None;
    let mut last_app: Option<String> = None;
    let mut last_layer: Option<Option<u8>> = None;
    let mut last_auto_theme: Option<u8> = None;
    let mut metrics: Option<MetricsSampler> = None;

    let mut audio_guard: Option<AudioCaptureGuard> = None;
    let mut active_audio_source = String::new();
    let mut audio_backoff = AudioRetryBackoff::new(Duration::from_secs(5));

    let mut last_vol_poll = Instant::now() - Duration::from_secs(10);
    let mut last_app_poll = Instant::now() - Duration::from_secs(10);
    let mut last_metrics_poll = Instant::now() - Duration::from_secs(10);
    let mut last_media_poll = Instant::now() - Duration::from_secs(10);
    let mut last_theme_poll = Instant::now() - Duration::from_secs(60);

    while !shared.stop.load(Ordering::SeqCst) {
        // Deep Dormant Mode: drop audio stream + sysinfo immediately, sleep long (~0.0% CPU!)
        if shared.dormant.load(Ordering::SeqCst)
            || shared.hid.connection_state() != ConnectionState::Active
        {
            if audio_guard.take().is_some() {
                active_audio_source.clear();
            }
            metrics = None;
            last_vol = None;
            last_layer = None;
            last_auto_theme = None;
            thread::sleep(Duration::from_millis(1000));
            continue;
        }

        let cfg = shared
            .cfg
            .lock()
            .map(|g| g.clone())
            .unwrap_or_default();
        let safe_mode = shared.hid.is_safe_mode();

        // 1. Audio-Reactive Stream Lifecycle (only open when toggled ON & not Safe Mode!)
        let want_audio = cfg.audio_viz_enabled && !safe_mode;
        if !want_audio {
            if audio_guard.take().is_some() {
                active_audio_source.clear();
            }
            audio_backoff.reset();
            if let Ok(mut f) = shared.fft_snap.lock() {
                f.active = false;
                f.energy = 0;
                f.beat = false;
                f.bands = [0; 32];
                f.hz = 0;
                f.status_note = if safe_mode {
                    "Paused (Hardware Safe Mode)".into()
                } else {
                    "Idle".into()
                };
            }
        } else if (audio_guard.is_none() || active_audio_source != cfg.audio_source_id)
            && audio_backoff.should_attempt(&cfg.audio_source_id)
        {
            audio_guard = None;
            active_audio_source = cfg.audio_source_id.clone();
            let sc = shared.clone();
            let src_name = active_audio_source.clone();
            let analyzer = Arc::new(Mutex::new(FftAnalyzer::new()));
            let ring = Arc::new(Mutex::new(Vec::<f32>::with_capacity(512)));
            let last_send = Arc::new(Mutex::new(Instant::now() - Duration::from_secs(1)));
            let rate_win = Arc::new(Mutex::new((Instant::now(), 0u8, 0u8)));

            let cb = Box::new(move |samples: &[f32], sr: u32| {
                if sc.dormant.load(Ordering::SeqCst) || sc.hid.is_safe_mode() {
                    return;
                }
                let block = {
                    let mut r = match ring.lock() {
                        Ok(g) => g,
                        Err(_) => return,
                    };
                    r.extend_from_slice(samples);
                    if r.len() < 256 {
                        return;
                    }
                    let start = r.len() - 256;
                    let b: Vec<f32> = r[start..].to_vec();
                    r.clear();
                    b
                };

                let (sens, mode) = sc
                    .cfg
                    .lock()
                    .map(|c| (c.audio_sensitivity, c.audio_viz_mode))
                    .unwrap_or((1.2, AudioVizMode::SeascapeRipples));

                let frame = match analyzer.lock() {
                    Ok(mut a) => a.process_block(&block, sr, sens),
                    Err(_) => return,
                };

                let now = Instant::now();
                let should_send = last_send
                    .lock()
                    .map(|mut ls| {
                        if now.duration_since(*ls) >= Duration::from_millis(62) {
                            *ls = now;
                            true
                        } else {
                            false
                        }
                    })
                    .unwrap_or(false);

                let mut sent_ok = false;
                if should_send {
                    match mode {
                        AudioVizMode::SeascapeRipples => {
                            let gaming = sc
                                .hid
                                .latest_status()
                                .map(|s| s.gaming_mode)
                                .unwrap_or(false);
                            if !gaming {
                                sent_ok = sc
                                    .hid
                                    .send_command(HidCommand::SendAudioPulse {
                                        energy: frame.energy,
                                        beat: frame.beat,
                                        col_hint: frame.col_hint,
                                    })
                                    .is_ok();
                            }
                        }
                        AudioVizMode::VuMeterFn | AudioVizMode::VuMeterNumbers => {
                            let row = if mode == AudioVizMode::VuMeterFn {
                                OsdRow::Fn
                            } else {
                                OsdRow::Numbers
                            };
                            let lvl = ((frame.energy as u16 * 100) / 255) as u8;
                            let rgb = if frame.beat {
                                [120, 235, 255]
                            } else {
                                [36, 200, 175]
                            };
                            sent_ok = submit_osd_inner(
                                &sc,
                                VizPriority::Audio,
                                OsdBarRequest {
                                    style: OsdStyle::Vu,
                                    row_sel: row,
                                    level: lvl,
                                    rgb,
                                    dur_100ms: 3,
                                    trough: false,
                                    fade: false,
                                },
                                Duration::from_millis(80),
                            );
                        }
                    }
                }

                let cur_hz = rate_win
                    .lock()
                    .map(|mut rw| {
                        if sent_ok {
                            rw.1 = rw.1.saturating_add(1);
                        }
                        if now.duration_since(rw.0) >= Duration::from_secs(1) {
                            rw.2 = rw.1;
                            rw.1 = 0;
                            rw.0 = now;
                        }
                        rw.2
                    })
                    .unwrap_or(0);

                if let Ok(mut snap) = sc.fft_snap.lock() {
                    snap.active = true;
                    snap.source = src_name.clone();
                    snap.energy = frame.energy;
                    snap.beat = frame.beat;
                    snap.col_hint = frame.col_hint;
                    snap.bands = frame.bands;
                    snap.hz = cur_hz;
                    snap.status_note = format!("Streaming · {} Hz", cur_hz);
                }
            });

            match start_system_audio_capture(&cfg.audio_source_id, cb) {
                Ok(guard) => {
                    audio_guard = Some(guard);
                    audio_backoff.reset();
                }
                Err(err) => {
                    audio_backoff.record_failure(&cfg.audio_source_id);
                    if let Ok(mut f) = shared.fft_snap.lock() {
                        f.active = false;
                        f.status_note = err;
                    }
                }
            }
        }

        // 2. Volume / Mute OSD Monitor (150 ms lightweight OS read; 0 USB packets when unchanged!)
        if cfg.volume_osd_enabled && !safe_mode && last_vol_poll.elapsed() >= Duration::from_millis(150)
        {
            last_vol_poll = Instant::now();
            if let Some(vol) = get_system_volume() {
                if let Some(prev) = last_vol {
                    if prev != vol {
                        submit_osd_inner(
                            &shared,
                            VizPriority::Volume,
                            volume_to_osd_request(vol),
                            Duration::from_millis(1500),
                        );
                    }
                }
                last_vol = Some(vol);
            }
        }

        // 3. Foreground Active-Window Watcher + Per-App Layer Switcher (450 ms)
        if last_app_poll.elapsed() >= Duration::from_millis(450) {
            last_app_poll = Instant::now();
            let app = get_foreground_app();
            if app != last_app {
                last_app = app.clone();
                if let Ok(cb_g) = shared.on_app_change.lock() {
                    if let Some(cb) = cb_g.as_ref() {
                        cb(app.as_deref());
                    }
                }
                if !safe_mode {
                    let desired = match_app_layer(app.as_deref(), &cfg.app_layers);
                    if last_layer != Some(desired) {
                        if shared.hid.send_command(HidCommand::SetAppLayer(desired)).is_ok() {
                            last_layer = Some(desired);
                            if cfg.focus_flash_enabled && desired.is_some() {
                                submit_osd_inner(
                                    &shared,
                                    VizPriority::Event,
                                    focus_flash_osd_request(),
                                    Duration::from_millis(450),
                                );
                            }
                        }
                    }
                }
            }
        }

        // 4. OS Media Track-Change Flash (Windows SMTC / Linux MPRIS2; 1.0 s)
        if cfg.media_osd_enabled && !safe_mode && last_media_poll.elapsed() >= Duration::from_secs(1)
        {
            last_media_poll = Instant::now();
            if let Some(title) = os_media_session_title() {
                if last_media.as_deref() != Some(title.as_str()) {
                    if last_media.is_some() {
                        submit_osd_inner(
                            &shared,
                            VizPriority::Event,
                            media_change_osd_request(),
                            Duration::from_millis(550),
                        );
                    }
                    last_media = Some(title);
                }
            }
        }

        // 5. System CPU / RAM Ambient Meter Bar on F1-F12 (1.5 s, Priority 4 — yields to Volume/Game/Audio)
        if cfg.metrics_bar_enabled && !safe_mode {
            if last_metrics_poll.elapsed() >= Duration::from_millis(1500) {
                last_metrics_poll = Instant::now();
                let sampler = metrics.get_or_insert_with(MetricsSampler::new);
                let req = sampler.sample_osd(cfg.metrics_kind);
                submit_osd_inner(&shared, VizPriority::Ambient, req, Duration::from_millis(1400));
            }
        } else {
            metrics = None;
        }

        // 6. Auto-Time Seascape Theme (checked every 30 s)
        if cfg.auto_time_theme && !safe_mode && last_theme_poll.elapsed() >= Duration::from_secs(30)
        {
            last_theme_poll = Instant::now();
            let tid = theme_for_hour(chrono::Local::now().hour());
            if last_auto_theme != Some(tid)
                && shared.hid.send_command(HidCommand::SetTheme(tid)).is_ok()
            {
                last_auto_theme = Some(tid);
            }
        }

        thread::sleep(Duration::from_millis(75));
    }

    drop(audio_guard);
}
