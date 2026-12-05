// SPDX-License-Identifier: GPL-2.0-or-later
//! Loopback-only synchronous HTTP REST + SSE Local Control API (127.0.0.1:27182).
//!
//! Serves both external integrations (G HUB macros, OBS, Stream Deck, Home Assistant, custom game mods)
//! and internal IPC for the ephemeral `--ui` window and `--send` CLI mode.

use std::collections::VecDeque;
use std::io::Read;
use std::path::PathBuf;
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

use chrono::Timelike;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use tiny_http::{Header, Method, Request, Response, Server, StatusCode};

use crate::config::AppConfig;
use crate::hid_actor::{ConnectionState, HidCommand, HidError, HidHandle, HidResponse};
use crate::platform::{list_audio_sources, os_id};
use crate::protocol::*;
use crate::visualizations::{VisualizationEngine, VizPriority};

const MAX_BODY_BYTES: usize = 64 * 1024;
const MAX_LOG_ENTRIES: usize = 60;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ApiLogEntry {
    pub ts: String,
    pub method: String,
    pub path: String,
    pub status: u16,
}

#[derive(Default)]
pub struct ApiCallbacks {
    pub config_path: Option<PathBuf>,
    pub on_open_ui: Option<Arc<dyn Fn() + Send + Sync>>,
    pub on_config_changed: Option<Arc<dyn Fn(&AppConfig) + Send + Sync>>,
}

pub struct LocalApiServer {
    port: u16,
    stop: Arc<AtomicBool>,
    logs: Arc<Mutex<VecDeque<ApiLogEntry>>>,
    worker: Mutex<Option<JoinHandle<()>>>,
}

impl LocalApiServer {
    pub fn start(
        port: u16,
        hid: HidHandle,
        viz: Arc<VisualizationEngine>,
        cfg: Arc<Mutex<AppConfig>>,
        callbacks: Option<ApiCallbacks>,
    ) -> Result<Self, String> {
        let srv = Server::http(("127.0.0.1", port))
            .map_err(|e| format!("Failed binding Local API on 127.0.0.1:{port}: {e}"))?;
        let actual_port = srv
            .server_addr()
            .to_ip()
            .map(|a| a.port())
            .unwrap_or(port);

        let stop = Arc::new(AtomicBool::new(false));
        let logs = Arc::new(Mutex::new(VecDeque::with_capacity(MAX_LOG_ENTRIES)));
        let cb = Arc::new(callbacks.unwrap_or_default());

        let s_c = stop.clone();
        let l_c = logs.clone();
        let jh = thread::Builder::new()
            .name("terra-nova-api".into())
            .spawn(move || api_loop(srv, s_c, hid, viz, cfg, l_c, cb))
            .map_err(|e| format!("Failed spawning API thread: {e}"))?;

        Ok(Self {
            port: actual_port,
            stop,
            logs,
            worker: Mutex::new(Some(jh)),
        })
    }

    pub fn port(&self) -> u16 {
        self.port
    }

    pub fn recent_logs(&self) -> Vec<ApiLogEntry> {
        self.logs
            .lock()
            .map(|g| g.iter().cloned().collect())
            .unwrap_or_default()
    }

    pub fn shutdown(&self) {
        self.stop.store(true, Ordering::SeqCst);
        if let Ok(mut g) = self.worker.lock() {
            if let Some(jh) = g.take() {
                let _ = jh.join();
            }
        }
    }
}

fn json_response(status: u16, body: Value) -> Response<std::io::Cursor<Vec<u8>>> {
    let bytes = serde_json::to_vec(&body).unwrap_or_else(|_| b"{}".to_vec());
    let mut resp = Response::from_data(bytes).with_status_code(StatusCode(status));
    if let Ok(h) = Header::from_bytes("Content-Type", "application/json") {
        resp.add_header(h);
    }
    if let Ok(h) = Header::from_bytes("Cache-Control", "no-store") {
        resp.add_header(h);
    }
    resp
}

fn check_auth(req: &Request, cfg: &AppConfig) -> bool {
    if !cfg.api_require_auth {
        return true;
    }
    let expected = format!("Bearer {}", cfg.api_token);
    req.headers().iter().any(|h| {
        h.field.as_str().as_str().eq_ignore_ascii_case("authorization")
            && h.value.as_str().trim() == expected
    })
}

fn read_json_body(req: &mut Request) -> Result<Value, u16> {
    if let Some(len) = req.body_length() {
        if len > MAX_BODY_BYTES {
            return Err(413);
        }
    }
    let mut buf = Vec::new();
    let n = req
        .as_reader()
        .take((MAX_BODY_BYTES + 1) as u64)
        .read_to_end(&mut buf)
        .map_err(|_| 400u16)?;
    if n > MAX_BODY_BYTES {
        return Err(413);
    }
    if buf.is_empty() {
        return Ok(json!({}));
    }
    serde_json::from_slice(&buf).map_err(|_| 400u16)
}

fn map_hid_err(err: HidError) -> (u16, Value) {
    match err {
        HidError::Dormant => (
            503,
            json!({ "ok": false, "error": "keyboard_disconnected", "dormant": true }),
        ),
        HidError::DfuPaused => (
            503,
            json!({ "ok": false, "error": "dfu_paused", "dfu_paused": true }),
        ),
        HidError::SafeModeBlocked => (
            423,
            json!({ "ok": false, "error": "safe_mode_blocked", "hint": "Press Fn+S on keyboard to unlock" }),
        ),
        other => (500, json!({ "ok": false, "error": other.to_string() })),
    }
}

fn parse_rgb(val: Option<&Value>, default: [u8; 3]) -> [u8; 3] {
    if let Some(arr) = val.and_then(|v| v.as_array()) {
        if arr.len() >= 3 {
            return [
                arr[0].as_u64().unwrap_or(default[0] as u64).min(255) as u8,
                arr[1].as_u64().unwrap_or(default[1] as u64).min(255) as u8,
                arr[2].as_u64().unwrap_or(default[2] as u64).min(255) as u8,
            ];
        }
    }
    default
}

fn api_loop(
    srv: Server,
    stop: Arc<AtomicBool>,
    hid: HidHandle,
    viz: Arc<VisualizationEngine>,
    cfg: Arc<Mutex<AppConfig>>,
    logs: Arc<Mutex<VecDeque<ApiLogEntry>>>,
    callbacks: Arc<ApiCallbacks>,
) {
    let mut ui_last_heartbeat: Option<Instant> = None;

    while !stop.load(Ordering::SeqCst) {
        if let Some(hb) = ui_last_heartbeat {
            if hb.elapsed() > Duration::from_secs(4) {
                hid.set_ui_active(false);
                ui_last_heartbeat = None;
            }
        }

        let mut req = match srv.recv_timeout(Duration::from_millis(120)) {
            Ok(Some(r)) => r,
            _ => continue,
        };

        let method = req.method().clone();
        let raw_url = req.url().to_string();
        let path = raw_url.split('?').next().unwrap_or("/").to_string();

        // CORS preflight for local browser tools
        if method == Method::Options {
            let mut resp = Response::empty(204);
            if let Ok(h) = Header::from_bytes("Access-Control-Allow-Origin", "http://127.0.0.1") {
                resp.add_header(h);
            }
            if let Ok(h) = Header::from_bytes("Access-Control-Allow-Headers", "Authorization, Content-Type") {
                resp.add_header(h);
            }
            if let Ok(h) = Header::from_bytes("Access-Control-Allow-Methods", "GET, POST, OPTIONS") {
                resp.add_header(h);
            }
            let _ = req.respond(resp);
            continue;
        }

        let cfg_snap = cfg.lock().map(|g| g.clone()).unwrap_or_default();
        if !check_auth(&req, &cfg_snap) {
            let _ = req.respond(json_response(
                401,
                json!({ "ok": false, "error": "unauthorized" }),
            ));
            record_log(&logs, &method, &path, 401);
            continue;
        }

        // Handle SSE live event stream on a detached thread so main API loop stays instant
        if method == Method::Get && path == "/api/v1/events" {
            let h_c = hid.clone();
            let s_c = stop.clone();
            record_log(&logs, &method, &path, 200);
            let _ = thread::Builder::new().name("tn-api-sse".into()).spawn(move || {
                use std::io::Write;
                let mut stream = req.into_writer();
                let _ = write!(
                    stream,
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\nConnection: keep-alive\r\n\r\n"
                );
                let _ = stream.flush();
                while !s_c.load(Ordering::SeqCst) {
                    let cs = h_c.connection_state();
                    let payload = json!({
                        "connected": cs == ConnectionState::Active,
                        "dormant": cs == ConnectionState::Dormant,
                        "dfu_paused": cs == ConnectionState::DfuPaused,
                        "status": h_c.latest_status(),
                    });
                    if write!(stream, "event: status\ndata: {payload}\n\n").is_err()
                        || stream.flush().is_err()
                    {
                        break;
                    }
                    thread::sleep(Duration::from_secs(1));
                }
            });
            continue;
        }

        let (status_code, resp_json) = handle_route(
            &method,
            &path,
            &mut req,
            &hid,
            &viz,
            &cfg,
            &logs,
            &callbacks,
            &mut ui_last_heartbeat,
        );

        let _ = req.respond(json_response(status_code, resp_json));
        if path != "/api/v1/ui/heartbeat" && path != "/api/v1/fft" && path != "/api/v1/logs" {
            record_log(&logs, &method, &path, status_code);
        }
    }
}

fn record_log(logs: &Arc<Mutex<VecDeque<ApiLogEntry>>>, method: &Method, path: &str, status: u16) {
    if let Ok(mut g) = logs.lock() {
        if g.len() >= MAX_LOG_ENTRIES {
            g.pop_front();
        }
        let now = chrono::Local::now();
        g.push_back(ApiLogEntry {
            ts: format!("{:02}:{:02}:{:02}", now.hour(), now.minute(), now.second()),
            method: method.as_str().to_string(),
            path: path.to_string(),
            status,
        });
    }
}

#[allow(clippy::too_many_arguments)]
fn handle_route(
    method: &Method,
    path: &str,
    req: &mut Request,
    hid: &HidHandle,
    viz: &Arc<VisualizationEngine>,
    cfg: &Arc<Mutex<AppConfig>>,
    logs: &Arc<Mutex<VecDeque<ApiLogEntry>>>,
    callbacks: &Arc<ApiCallbacks>,
    ui_last_heartbeat: &mut Option<Instant>,
) -> (u16, Value) {
    let cs = hid.connection_state();

    match (method, path) {
        (&Method::Get, "/api/v1/info") => (
            200,
            json!({
                "ok": true,
                "name": "Terra Nova Native Daemon",
                "version": env!("CARGO_PKG_VERSION"),
                "os": os_id(),
                "protocol_version": 3,
                "connected": cs == ConnectionState::Active,
                "dormant": cs == ConnectionState::Dormant,
                "dfu_paused": cs == ConnectionState::DfuPaused,
                "audio_sources": list_audio_sources(),
            }),
        ),

        (&Method::Get, "/api/v1/status") => (
            200,
            json!({
                "ok": true,
                "connected": cs == ConnectionState::Active,
                "dormant": cs == ConnectionState::Dormant,
                "dfu_paused": cs == ConnectionState::DfuPaused,
                "status": hid.latest_status(),
            }),
        ),

        (&Method::Get, "/api/v1/fft") => (200, json!({ "ok": true, "fft": viz.fft_snapshot() })),

        (&Method::Get, "/api/v1/logs") => {
            let entries: Vec<ApiLogEntry> = logs
                .lock()
                .map(|g| g.iter().cloned().collect())
                .unwrap_or_default();
            (200, json!({ "ok": true, "logs": entries }))
        }

        (&Method::Get, "/api/v1/config") => {
            let c = cfg.lock().map(|g| g.clone()).unwrap_or_default();
            (200, json!({ "ok": true, "config": c }))
        }

        (&Method::Post, "/api/v1/config") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => match serde_json::from_value::<AppConfig>(val) {
                Err(e) => (400, json!({ "ok": false, "error": format!("bad_config: {e}") })),
                Ok(new_cfg) => {
                    if let Ok(mut g) = cfg.lock() {
                        *g = new_cfg.clone();
                    }
                    viz.apply_config(new_cfg.clone());
                    if let Some(p) = &callbacks.config_path {
                        let _ = new_cfg.save(p);
                    }
                    if let Some(cb) = &callbacks.on_config_changed {
                        cb(&new_cfg);
                    }
                    (200, json!({ "ok": true, "config": new_cfg }))
                }
            },
        },

        (&Method::Get, "/api/v1/health") => match hid.send_command(HidCommand::GetHealth) {
            Ok(HidResponse::Health(rep)) => (200, json!({ "ok": true, "health": rep })),
            Ok(_) => (500, json!({ "ok": false, "error": "unexpected_response" })),
            Err(e) => map_hid_err(e),
        },

        (&Method::Post, "/api/v1/health/reset") => match hid.send_command(HidCommand::ResetHealth) {
            Ok(_) => (200, json!({ "ok": true })),
            Err(e) => map_hid_err(e),
        },

        (&Method::Get, "/api/v1/trainer") => match hid.send_command(HidCommand::GetTrainerStats) {
            Ok(HidResponse::TrainerStats(mt)) => (200, json!({ "ok": true, "trainer": mt })),
            Ok(_) => (500, json!({ "ok": false, "error": "unexpected_response" })),
            Err(e) => map_hid_err(e),
        },

        (&Method::Post, "/api/v1/trainer/reset") => {
            match hid.send_command(HidCommand::ResetTrainerStats) {
                Ok(_) => (200, json!({ "ok": true })),
                Err(e) => map_hid_err(e),
            }
        }

        (&Method::Post, "/api/v1/theme") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let tid = if let Some(s) = val.get("theme").and_then(|v| v.as_str()) {
                    if s.eq_ignore_ascii_case("auto") {
                        theme_for_hour(chrono::Local::now().hour())
                    } else if let Some(id) = theme_id_from_name(s) {
                        id
                    } else {
                        return (400, json!({ "ok": false, "error": "unknown_theme" }));
                    }
                } else if let Some(n) = val.get("theme").and_then(|v| v.as_u64()) {
                    (n % 4) as u8
                } else {
                    return (400, json!({ "ok": false, "error": "missing_theme" }));
                };
                match hid.send_command(HidCommand::SetTheme(tid)) {
                    Ok(_) => (200, json!({ "ok": true, "theme": theme_name(tid) })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/custom-theme") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let apply_now = val.get("apply_now").and_then(|v| v.as_bool()).unwrap_or(true);
                let pal_val = val.get("palette").unwrap_or(&val);
                let pal = match serde_json::from_value::<CustomThemePalette>(pal_val.clone()) {
                    Ok(p) => p,
                    Err(e) => return (400, json!({ "ok": false, "error": format!("bad_palette: {e}") })),
                };
                match hid.send_command(HidCommand::SetCustomTheme { palette: pal, apply_now }) {
                    Ok(_) => (200, json!({ "ok": true })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/alert") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let r = val.get("r").and_then(|v| v.as_u64()).unwrap_or(0).min(255) as u8;
                let g = val.get("g").and_then(|v| v.as_u64()).unwrap_or(220).min(255) as u8;
                let b = val.get("b").and_then(|v| v.as_u64()).unwrap_or(255).min(255) as u8;
                let dur = if let Some(ms) = val.get("duration_ms").and_then(|v| v.as_u64()) {
                    ((ms.min(25_000) + 50) / 100).min(250) as u8
                } else {
                    val.get("dur_100ms").and_then(|v| v.as_u64()).unwrap_or(15).min(250) as u8
                };
                match hid.send_command(HidCommand::SetAlert { r, g, b, dur_100ms: dur }) {
                    Ok(_) => (200, json!({ "ok": true })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/osd") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                if cs == ConnectionState::Dormant {
                    return map_hid_err(HidError::Dormant);
                }
                if cs == ConnectionState::DfuPaused {
                    return map_hid_err(HidError::DfuPaused);
                }
                if hid.is_safe_mode() {
                    return map_hid_err(HidError::SafeModeBlocked);
                }
                let style = match val
                    .get("style")
                    .and_then(|v| v.as_str())
                    .unwrap_or("bar")
                    .to_ascii_lowercase()
                    .as_str()
                {
                    "bar" => OsdStyle::Bar,
                    "pulse" => OsdStyle::Pulse,
                    "edge_flash" => OsdStyle::EdgeFlash,
                    "vu" => OsdStyle::Vu,
                    "clear" => OsdStyle::Clear,
                    _ => return (400, json!({ "ok": false, "error": "unknown_osd_style" })),
                };
                let row_sel = match val
                    .get("row")
                    .and_then(|v| v.as_str())
                    .unwrap_or("numbers")
                    .to_ascii_lowercase()
                    .as_str()
                {
                    "fn" => OsdRow::Fn,
                    "numbers" => OsdRow::Numbers,
                    "edges" => OsdRow::Edges,
                    _ => return (400, json!({ "ok": false, "error": "unknown_osd_row" })),
                };
                let level = val.get("level").and_then(|v| v.as_u64()).unwrap_or(50).min(100) as u8;
                let rgb = parse_rgb(val.get("rgb"), [56, 189, 248]);
                let dur_ms = val.get("duration_ms").and_then(|v| v.as_u64()).unwrap_or(1500);
                let dur_100ms = if style == OsdStyle::Clear || dur_ms == 0 {
                    0
                } else {
                    ((dur_ms.min(25_000) + 50) / 100).clamp(1, 250) as u8
                };
                let trough = val.get("trough").and_then(|v| v.as_bool()).unwrap_or(true);
                let fade = val.get("fade").and_then(|v| v.as_bool()).unwrap_or(true);
                let osd = OsdBarRequest {
                    style,
                    row_sel,
                    level,
                    rgb,
                    dur_100ms,
                    trough,
                    fade,
                };
                let ok = viz.submit_osd(
                    VizPriority::Event,
                    osd,
                    Duration::from_millis((dur_100ms as u64 * 100).max(200)),
                );
                if ok {
                    (200, json!({ "ok": true }))
                } else {
                    (409, json!({ "ok": false, "error": "preempted_or_failed" }))
                }
            }
        },

        (&Method::Post, "/api/v1/audio-pulse") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let energy = val.get("energy").and_then(|v| v.as_u64()).unwrap_or(120).min(255) as u8;
                let beat = val.get("beat").and_then(|v| v.as_bool()).unwrap_or(false);
                let col_hint = val.get("col").and_then(|v| v.as_u64()).unwrap_or(0xFF).min(255) as u8;
                match hid.send_command(HidCommand::SendAudioPulse { energy, beat, col_hint }) {
                    Ok(_) => (200, json!({ "ok": true })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/tactical") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let tac = TacticalState {
                    active: val.get("active").and_then(|v| v.as_bool()).unwrap_or(false),
                    slot: val.get("slot").and_then(|v| v.as_u64()).unwrap_or(0).min(5) as u8,
                    c4_leds: val
                        .get("c4")
                        .or_else(|| val.get("c4_leds"))
                        .and_then(|v| v.as_u64())
                        .unwrap_or(0)
                        .min(12) as u8,
                    ammo_low: val.get("ammo_low").and_then(|v| v.as_bool()).unwrap_or(false),
                    hp_pct: val.get("hp_pct").and_then(|v| v.as_u64()).unwrap_or(0).min(100) as u8,
                    flash_lvl: val.get("flash_lvl").and_then(|v| v.as_u64()).unwrap_or(0).min(255) as u8,
                    defuse_kit: val.get("defuse_kit").and_then(|v| v.as_bool()).unwrap_or(false),
                    kill_pulse: val.get("kill_pulse").and_then(|v| v.as_bool()).unwrap_or(false),
                };
                match hid.send_command(HidCommand::SetTactical(tac)) {
                    Ok(_) => (200, json!({ "ok": true })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/flags") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let enc_socd = |v: Option<&Value>| -> Option<u8> {
                    let x = v?;
                    if let Some(n) = x.as_u64() {
                        return Some(n.min(2) as u8);
                    }
                    match x.as_str()?.to_ascii_lowercase().as_str() {
                        "off" => Some(0),
                        "neutral" => Some(1),
                        "last" => Some(2),
                        _ => None,
                    }
                };
                let patch = RuntimeFlagsPatch {
                    socd_ad: enc_socd(val.get("socd_ad")),
                    socd_ws: enc_socd(val.get("socd_ws")),
                    debounce_mode: val.get("debounce_mode").and_then(|v| v.as_u64()).map(|n| n.min(1) as u8),
                    debounce_ms: val.get("debounce_ms").and_then(|v| v.as_u64()).map(|n| n.clamp(3, 15) as u8),
                    trainer_strict: val.get("trainer_strict").and_then(|v| v.as_bool()),
                    rain: val.get("rain").and_then(|v| v.as_bool()),
                };
                match hid.send_command(HidCommand::SetRuntimeFlags(patch)) {
                    Ok(_) => (200, json!({ "ok": true })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/layer") => match read_json_body(req) {
            Err(code) => (code, json!({ "ok": false, "error": "invalid_body" })),
            Ok(val) => {
                let layer = val.get("layer").and_then(|v| v.as_u64()).map(|n| n.min(255) as u8);
                match hid.send_command(HidCommand::SetAppLayer(layer)) {
                    Ok(_) => (200, json!({ "ok": true, "layer": layer })),
                    Err(e) => map_hid_err(e),
                }
            }
        },

        (&Method::Post, "/api/v1/clear") => {
            viz.clear_arbiter();
            match hid.send_command(HidCommand::ClearAllVisuals) {
                Ok(_) => (200, json!({ "ok": true })),
                Err(e) => map_hid_err(e),
            }
        }

        (&Method::Post, "/api/v1/dfu/pause") => {
            viz.set_dormant(true);
            match hid.pause_for_dfu() {
                Ok(()) => (200, json!({ "ok": true, "dfu_paused": true })),
                Err(e) => map_hid_err(e),
            }
        }

        (&Method::Post, "/api/v1/dfu/resume") => {
            hid.resume_from_dfu();
            viz.set_dormant(false);
            (200, json!({ "ok": true, "dfu_paused": false }))
        }

        (&Method::Post, "/api/v1/ui/heartbeat") => {
            hid.set_ui_active(true);
            *ui_last_heartbeat = Some(Instant::now());
            (200, json!({ "ok": true }))
        }

        (&Method::Post, "/api/v1/ui/open") => {
            if let Some(cb) = &callbacks.on_open_ui {
                cb();
            }
            (200, json!({ "ok": true }))
        }

        _ => (404, json!({ "ok": false, "error": "not_found" })),
    }
}
