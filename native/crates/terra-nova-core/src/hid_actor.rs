// SPDX-License-Identifier: GPL-2.0-or-later
//! Single-threaded RawHID (0xFF60) actor with Deep Dormant low-power disconnected standby.
//!
//! 100% of hidapi open/read/write/close operations run strictly on ONE dedicated OS thread
//! so macOS IOKit runloop teardown is rock-solid and background idle cost stays minimal.

use std::sync::{
    atomic::{AtomicBool, AtomicU8, Ordering},
    mpsc::{self, Receiver, RecvTimeoutError, Sender},
    Arc, Mutex,
};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};

use crate::protocol::*;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum ConnectionState {
    Dormant = 0,
    Active = 1,
    DfuPaused = 2,
}

impl ConnectionState {
    fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Active,
            2 => Self::DfuPaused,
            _ => Self::Dormant,
        }
    }
}

#[derive(Debug, Clone)]
pub enum HidError {
    Dormant,
    DfuPaused,
    SafeModeBlocked,
    Io(String),
    ShuttingDown,
}

impl std::fmt::Display for HidError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Dormant => write!(f, "keyboard_disconnected"),
            Self::DfuPaused => write!(f, "dfu_paused"),
            Self::SafeModeBlocked => write!(f, "safe_mode_blocked"),
            Self::Io(e) => write!(f, "hid_io_error: {e}"),
            Self::ShuttingDown => write!(f, "actor_shutting_down"),
        }
    }
}

#[derive(Debug, Clone)]
pub enum HidCommand {
    GetStatus,
    GetTrainerStats,
    ResetTrainerStats,
    GetHealth,
    ResetHealth,
    SetTheme(u8),
    SetCustomTheme { palette: CustomThemePalette, apply_now: bool },
    SetAlert { r: u8, g: u8, b: u8, dur_100ms: u8 },
    SetOsdBar(OsdBarRequest),
    SendAudioPulse { energy: u8, beat: bool, col_hint: u8 },
    SetTactical(TacticalState),
    SetRuntimeFlags(RuntimeFlagsPatch),
    SetAppLayer(Option<u8>),
    ClearAllVisuals,
}

#[derive(Debug, Clone)]
pub enum HidResponse {
    Ack,
    Status(KeyboardStatus),
    TrainerStats(TrainerStats),
    Health(SwitchHealthReport),
}

#[derive(Debug, Clone, Copy)]
pub struct HidActorConfig {
    pub dormant_poll_ms: u64,
    pub active_idle_poll_ms: u64,
    pub active_ui_poll_ms: u64,
}

impl Default for HidActorConfig {
    fn default() -> Self {
        Self {
            dormant_poll_ms: 4000,
            active_idle_poll_ms: 2000,
            active_ui_poll_ms: 500,
        }
    }
}

pub trait HidTransport: Send + 'static {
    fn is_device_present(&mut self) -> bool;
    fn open(&mut self) -> Result<(), String>;
    fn close(&mut self);
    fn is_open(&self) -> bool;
    fn exchange(&mut self, packet: &[u8; REPORT_SIZE]) -> Result<[u8; REPORT_SIZE], String>;
}

pub struct RealHidTransport {
    api: Option<hidapi::HidApi>,
    dev: Option<hidapi::HidDevice>,
}

impl RealHidTransport {
    pub fn new() -> Self {
        Self { api: None, dev: None }
    }

    fn ensure_api(&mut self) -> Result<&mut hidapi::HidApi, String> {
        if self.api.is_none() {
            let api = hidapi::HidApi::new().map_err(|e| e.to_string())?;
            self.api = Some(api);
        }
        Ok(self.api.as_mut().unwrap())
    }

    fn find_best_path(&mut self) -> Option<std::ffi::CString> {
        let api = self.ensure_api().ok()?;
        let _ = api.refresh_devices();
        let mut matches: Vec<_> = api
            .device_list()
            .filter(|d| d.vendor_id() == VENDOR_ID && d.usage_page() == RAWHID_USAGE_PAGE)
            .collect();
        // Prefer wired USB (release_number != 0x0100) over 2.4G dongle (0x0100)
        matches.sort_by_key(|d| u8::from(d.release_number() == 0x0100));
        matches.first().map(|d| d.path().to_owned())
    }
}

impl Default for RealHidTransport {
    fn default() -> Self {
        Self::new()
    }
}

impl HidTransport for RealHidTransport {
    fn is_device_present(&mut self) -> bool {
        self.find_best_path().is_some()
    }

    fn open(&mut self) -> Result<(), String> {
        let path = self.find_best_path().ok_or_else(|| "device not found".to_string())?;
        let api = self.ensure_api()?;
        let dev = api.open_path(path.as_c_str()).map_err(|e| e.to_string())?;
        self.dev = Some(dev);
        Ok(())
    }

    fn close(&mut self) {
        self.dev = None;
    }

    fn is_open(&self) -> bool {
        self.dev.is_some()
    }

    fn exchange(&mut self, packet: &[u8; REPORT_SIZE]) -> Result<[u8; REPORT_SIZE], String> {
        let dev = self.dev.as_ref().ok_or_else(|| "not open".to_string())?;
        let mut wbuf = [0u8; REPORT_SIZE + 1];
        wbuf[1..].copy_from_slice(packet);
        if let Err(e) = dev.write(&wbuf) {
            self.dev = None;
            return Err(e.to_string());
        }
        let mut rbuf = [0u8; REPORT_SIZE];
        match dev.read_timeout(&mut rbuf, 450) {
            Ok(n) if n >= 2 => Ok(rbuf),
            Ok(_) => Err("timeout".into()),
            Err(e) => {
                self.dev = None;
                Err(e.to_string())
            }
        }
    }
}

enum ActorMsg {
    Cmd(HidCommand, Sender<Result<HidResponse, HidError>>),
    PauseForDfu(Sender<Result<(), HidError>>),
    ResumeFromDfu,
    Shutdown,
}

#[derive(Clone)]
pub struct HidHandle {
    tx: Sender<ActorMsg>,
    state: Arc<AtomicU8>,
    ui_active: Arc<AtomicBool>,
    latest_status: Arc<Mutex<Option<KeyboardStatus>>>,
    join: Arc<Mutex<Option<JoinHandle<()>>>>,
}

impl HidHandle {
    pub fn spawn_real(
        cfg: HidActorConfig,
        on_state: Box<dyn FnMut(ConnectionState) + Send + 'static>,
    ) -> Self {
        Self::spawn_with_transport(RealHidTransport::new(), cfg, on_state)
    }

    pub fn spawn_with_transport<T: HidTransport>(
        mut transport: T,
        cfg: HidActorConfig,
        mut on_state: Box<dyn FnMut(ConnectionState) + Send + 'static>,
    ) -> Self {
        let (tx, rx) = mpsc::channel::<ActorMsg>();
        let state = Arc::new(AtomicU8::new(ConnectionState::Dormant as u8));
        let ui_active = Arc::new(AtomicBool::new(false));
        let latest_status = Arc::new(Mutex::new(None));

        let st_c = state.clone();
        let ui_c = ui_active.clone();
        let ls_c = latest_status.clone();

        let jh = thread::Builder::new()
            .name("terra-nova-hid".into())
            .spawn(move || {
                actor_loop(&mut transport, cfg, rx, st_c, ui_c, ls_c, &mut on_state);
            })
            .expect("spawn HID actor thread");

        Self {
            tx,
            state,
            ui_active,
            latest_status,
            join: Arc::new(Mutex::new(Some(jh))),
        }
    }

    pub fn connection_state(&self) -> ConnectionState {
        ConnectionState::from_u8(self.state.load(Ordering::SeqCst))
    }

    pub fn latest_status(&self) -> Option<KeyboardStatus> {
        self.latest_status.lock().ok().and_then(|g| g.clone())
    }

    pub fn is_safe_mode(&self) -> bool {
        self.latest_status().map(|s| s.safe_mode).unwrap_or(false)
    }

    pub fn set_ui_active(&self, active: bool) {
        self.ui_active.store(active, Ordering::SeqCst);
    }

    pub fn send_command(&self, cmd: HidCommand) -> Result<HidResponse, HidError> {
        let cur = self.connection_state();
        if cur == ConnectionState::DfuPaused {
            return Err(HidError::DfuPaused);
        }
        if cur == ConnectionState::Dormant {
            return Err(HidError::Dormant);
        }
        let (rtx, rrx) = mpsc::channel();
        self.tx
            .send(ActorMsg::Cmd(cmd, rtx))
            .map_err(|_| HidError::ShuttingDown)?;
        rrx.recv_timeout(Duration::from_millis(1200))
            .map_err(|_| HidError::Io("actor_timeout".into()))?
    }

    pub fn pause_for_dfu(&self) -> Result<(), HidError> {
        let (rtx, rrx) = mpsc::channel();
        self.tx
            .send(ActorMsg::PauseForDfu(rtx))
            .map_err(|_| HidError::ShuttingDown)?;
        rrx.recv_timeout(Duration::from_millis(1500))
            .map_err(|_| HidError::Io("dfu_pause_timeout".into()))?
    }

    pub fn resume_from_dfu(&self) {
        let _ = self.tx.send(ActorMsg::ResumeFromDfu);
    }

    pub fn shutdown(&self) {
        let _ = self.tx.send(ActorMsg::Shutdown);
        if let Ok(mut guard) = self.join.lock() {
            if let Some(jh) = guard.take() {
                let _ = jh.join();
            }
        }
    }
}

fn set_state(
    state_atom: &AtomicU8,
    next: ConnectionState,
    on_state: &mut Box<dyn FnMut(ConnectionState) + Send + 'static>,
) {
    let prev = ConnectionState::from_u8(state_atom.swap(next as u8, Ordering::SeqCst));
    if prev != next {
        on_state(next);
    }
}

fn execute_cmd<T: HidTransport>(
    transport: &mut T,
    cmd: HidCommand,
    latest_status: &Arc<Mutex<Option<KeyboardStatus>>>,
) -> Result<HidResponse, HidError> {
    if matches!(cmd, HidCommand::ClearAllVisuals) {
        let _ = transport.exchange(&build_set_alert(0, 0, 0, 0));
        let _ = transport.exchange(&build_set_osd_bar(&OsdBarRequest {
            style: OsdStyle::Clear,
            row_sel: OsdRow::Numbers,
            level: 0,
            rgb: [0, 0, 0],
            dur_100ms: 0,
            trough: false,
            fade: false,
        }));
        let _ = transport.exchange(&build_set_tactical(&TacticalState::default()));
        return Ok(HidResponse::Ack);
    }

    let (pkt, expected_cmd) = match &cmd {
        HidCommand::GetStatus => (build_get_status(), CMD_GET_STATUS),
        HidCommand::GetTrainerStats => (build_get_trainer_stats(), CMD_GET_TRAINER_STATS),
        HidCommand::ResetTrainerStats => (build_reset_trainer_stats(), CMD_RESET_TRAINER_STATS),
        HidCommand::GetHealth => (build_get_health(), CMD_GET_HEALTH),
        HidCommand::ResetHealth => (build_reset_health(), CMD_RESET_HEALTH),
        HidCommand::SetTheme(id) => (build_set_theme(*id), CMD_SET_THEME),
        HidCommand::SetCustomTheme { palette, apply_now } => {
            (build_set_custom_theme(palette, *apply_now), CMD_SET_CUSTOM_THEME)
        }
        HidCommand::SetAlert { r, g, b, dur_100ms } => {
            (build_set_alert(*r, *g, *b, *dur_100ms), CMD_SET_ALERT)
        }
        HidCommand::SetOsdBar(req) => (build_set_osd_bar(req), CMD_SET_OSD_BAR),
        HidCommand::SendAudioPulse { energy, beat, col_hint } => {
            (build_audio_pulse(*energy, *beat, *col_hint), CMD_AUDIO_PULSE)
        }
        HidCommand::SetTactical(t) => (build_set_tactical(t), CMD_SET_TACTICAL),
        HidCommand::SetRuntimeFlags(p) => (build_set_runtime_flags(p), CMD_SET_RUNTIME_FLAGS),
        HidCommand::SetAppLayer(l) => (build_set_app_layer(*l), CMD_SET_APP_LAYER),
        HidCommand::ClearAllVisuals => unreachable!(),
    };

    let reply = transport.exchange(&pkt).map_err(HidError::Io)?;
    if reply[0] == 0xFF {
        return Err(HidError::SafeModeBlocked);
    }
    if reply[0] != VENDOR_PREFIX || reply[1] != expected_cmd {
        return Err(HidError::Io("unexpected_reply".into()));
    }

    match cmd {
        HidCommand::GetStatus => {
            let st = parse_status_reply(&reply).ok_or_else(|| HidError::Io("bad_status".into()))?;
            if let Ok(mut g) = latest_status.lock() {
                *g = Some(st.clone());
            }
            Ok(HidResponse::Status(st))
        }
        HidCommand::GetTrainerStats => {
            let mt = parse_trainer_stats_reply(&reply)
                .ok_or_else(|| HidError::Io("bad_trainer".into()))?;
            Ok(HidResponse::TrainerStats(mt))
        }
        HidCommand::GetHealth => {
            let h = parse_health_reply(&reply).ok_or_else(|| HidError::Io("bad_health".into()))?;
            Ok(HidResponse::Health(h))
        }
        _ => Ok(HidResponse::Ack),
    }
}

fn actor_loop<T: HidTransport>(
    transport: &mut T,
    cfg: HidActorConfig,
    rx: Receiver<ActorMsg>,
    state: Arc<AtomicU8>,
    ui_active: Arc<AtomicBool>,
    latest_status: Arc<Mutex<Option<KeyboardStatus>>>,
    on_state: &mut Box<dyn FnMut(ConnectionState) + Send + 'static>,
) {
    let mut last_tick = Instant::now() - Duration::from_secs(60);

    loop {
        let cur = ConnectionState::from_u8(state.load(Ordering::SeqCst));
        let poll_interval = match cur {
            ConnectionState::Dormant => Duration::from_millis(cfg.dormant_poll_ms),
            ConnectionState::DfuPaused => Duration::from_millis(500),
            ConnectionState::Active => {
                if ui_active.load(Ordering::SeqCst) {
                    Duration::from_millis(cfg.active_ui_poll_ms)
                } else {
                    Duration::from_millis(cfg.active_idle_poll_ms)
                }
            }
        };

        let elapsed = last_tick.elapsed();
        if elapsed >= poll_interval {
            last_tick = Instant::now();
            match cur {
                ConnectionState::Dormant => {
                    if transport.is_device_present() && transport.open().is_ok() {
                        match execute_cmd(transport, HidCommand::GetStatus, &latest_status) {
                            Ok(_) => set_state(&state, ConnectionState::Active, on_state),
                            Err(_) => transport.close(),
                        }
                    }
                }
                ConnectionState::Active => {
                    if !transport.is_open() && transport.open().is_err() {
                        if let Ok(mut g) = latest_status.lock() {
                            *g = None;
                        }
                        set_state(&state, ConnectionState::Dormant, on_state);
                    } else if execute_cmd(transport, HidCommand::GetStatus, &latest_status).is_err()
                    {
                        transport.close();
                        if let Ok(mut g) = latest_status.lock() {
                            *g = None;
                        }
                        set_state(&state, ConnectionState::Dormant, on_state);
                    }
                }
                ConnectionState::DfuPaused => {}
            }
        }

        let wait = poll_interval.saturating_sub(last_tick.elapsed()).min(Duration::from_millis(120));
        match rx.recv_timeout(wait) {
            Ok(ActorMsg::Shutdown) | Err(RecvTimeoutError::Disconnected) => {
                transport.close();
                break;
            }
            Ok(ActorMsg::PauseForDfu(reply_tx)) => {
                transport.close();
                if let Ok(mut g) = latest_status.lock() {
                    *g = None;
                }
                set_state(&state, ConnectionState::DfuPaused, on_state);
                let _ = reply_tx.send(Ok(()));
            }
            Ok(ActorMsg::ResumeFromDfu) => {
                set_state(&state, ConnectionState::Dormant, on_state);
                last_tick = Instant::now() - Duration::from_secs(60);
            }
            Ok(ActorMsg::Cmd(cmd, reply_tx)) => {
                let now_state = ConnectionState::from_u8(state.load(Ordering::SeqCst));
                let res = match now_state {
                    ConnectionState::DfuPaused => Err(HidError::DfuPaused),
                    ConnectionState::Dormant => Err(HidError::Dormant),
                    ConnectionState::Active => {
                        let r = execute_cmd(transport, cmd, &latest_status);
                        if matches!(r, Err(HidError::Io(_))) && !transport.is_open() {
                            if let Ok(mut g) = latest_status.lock() {
                                *g = None;
                            }
                            set_state(&state, ConnectionState::Dormant, on_state);
                        }
                        r
                    }
                };
                let _ = reply_tx.send(res);
            }
            Err(RecvTimeoutError::Timeout) => {}
        }
    }
}
