// SPDX-License-Identifier: GPL-2.0-or-later
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex,
};
use std::time::Duration;

use serde_json::json;
use terra_nova_core::api_server::LocalApiServer;
use terra_nova_core::config::AppConfig;
use terra_nova_core::games::cs2_gsi::Cs2GsiTracker;
use terra_nova_core::games::dota2_gsi::Dota2GsiTracker;
use terra_nova_core::games::ghub::{ghub_lua_script, ghub_macro_recipes};
use terra_nova_core::games::lol_live::LolLiveTracker;
use terra_nova_core::games::parse_steam_library_vdf;
use terra_nova_core::hid_actor::{ConnectionState, HidActorConfig, HidHandle, HidTransport};
use terra_nova_core::protocol::*;
use terra_nova_core::visualizations::VisualizationEngine;

#[test]
fn cs2_dota2_lol_parsers_and_ghub_bridge() {
    // 1. CS2 GSI tracker
    let mut cs2 = Cs2GsiTracker::new(40.0);
    let p1 = json!({
        "player": {
            "state": { "health": 18, "flashed": 190, "defusekit": true, "round_kills": 0 },
            "weapons": { "w1": { "type": "Rifle", "state": "active", "ammo_clip": 5, "ammo_clip_max": 30 } }
        },
        "round": { "phase": "live", "bomb": "planted" }
    });
    let st1 = cs2.update(&p1, 100.0);
    assert!(st1.active);
    assert_eq!(st1.slot, 1);
    assert_eq!(st1.c4_leds, 12);
    assert!(st1.ammo_low);
    assert_eq!(st1.hp_pct, 18);
    assert_eq!(st1.flash_lvl, 190);
    assert!(st1.defuse_kit);
    assert!(!st1.kill_pulse);

    let p2 = json!({
        "player": { "state": { "health": 100, "round_kills": 1 } },
        "round": { "phase": "live", "bomb": "planted" }
    });
    let st2 = cs2.update(&p2, 131.0);
    assert_eq!(st2.c4_leds, 3);
    assert!(st2.kill_pulse);
    // Standard-mode mirror produces an OSD edge flash on kill, never touching SOCD
    let mirror = cs2.standard_mode_osd(&st2).expect("kill mirror OSD");
    assert_eq!(mirror.style, OsdStyle::EdgeFlash);

    // 2. Dota 2 GSI tracker
    let mut dota = Dota2GsiTracker::new();
    let d1 = dota.update(&json!({
        "hero": { "health_percent": 22, "alive": true, "buyback_cooldown": 0 },
        "player": { "kills": 2 }
    }));
    assert_eq!(d1.unwrap().style, OsdStyle::Pulse); // low HP pulse
    let d2 = dota.update(&json!({
        "hero": { "health_percent": 90, "alive": true },
        "player": { "kills": 3 }
    }));
    assert_eq!(d2.unwrap().style, OsdStyle::EdgeFlash); // kill increment flash

    // 3. League of Legends Live Client Data
    let mut lol = LolLiveTracker::new();
    let _ = lol.update(&json!({
        "activePlayer": { "summonerName": "Player1", "championStats": { "currentHealth": 900.0, "maxHealth": 1000.0 } },
        "events": { "Events": [] }
    }));
    let l2 = lol.update(&json!({
        "activePlayer": { "summonerName": "Player1", "championStats": { "currentHealth": 800.0, "maxHealth": 1000.0 } },
        "events": { "Events": [{ "EventID": 1, "EventName": "ChampionKill", "KillerName": "Player1" }] }
    }));
    assert_eq!(l2.unwrap().style, OsdStyle::EdgeFlash);

    // 4. Steam VDF library folder parser & G HUB bridge
    let vdf = r#"
    "libraryfolders"
    {
        "0" { "path" "C:\\Program Files (x86)\\Steam" }
        "1" { "path" "D:\\SteamLibrary" }
    }"#;
    let libs = parse_steam_library_vdf(vdf);
    assert_eq!(libs.len(), 2);
    assert!(ghub_lua_script().contains("scrolllock"));
    assert!(!ghub_macro_recipes("terra-nova").is_empty());
}

struct ApiMockTransport {
    present: Arc<AtomicBool>,
    opened: bool,
    cmds: Arc<Mutex<Vec<u8>>>,
}

impl HidTransport for ApiMockTransport {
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
        if !self.present.load(Ordering::SeqCst) || !self.opened {
            self.opened = false;
            return Err("disconnected".into());
        }
        self.cmds.lock().unwrap().push(packet[1]);
        let mut out = [0u8; 32];
        out[0] = packet[0];
        out[1] = packet[1];
        if packet[1] == CMD_GET_STATUS {
            out[5] = 88;
            out[15] = 1;
            out[20] = 5;
        } else {
            out[2] = 1;
        }
        Ok(out)
    }
}

#[test]
fn local_api_routes_auth_validation_dfu_pause_and_dormant_503() {
    let present = Arc::new(AtomicBool::new(true));
    let cmds = Arc::new(Mutex::new(Vec::new()));
    let hid = HidHandle::spawn_with_transport(
        ApiMockTransport {
            present: present.clone(),
            opened: false,
            cmds: cmds.clone(),
        },
        HidActorConfig {
            dormant_poll_ms: 20,
            active_idle_poll_ms: 25,
            active_ui_poll_ms: 20,
        },
        Box::new(|_| {}),
    );
    for _ in 0..30 {
        if hid.connection_state() == ConnectionState::Active {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }

    let mut cfg = AppConfig::default();
    cfg.api_port = 0; // ephemeral loopback port
    cfg.api_require_auth = true;
    cfg.api_token = "secret_test_token_1234567890abcd".into();
    cfg.volume_osd_enabled = false;
    cfg.media_osd_enabled = false;

    let viz = Arc::new(VisualizationEngine::new(hid.clone(), cfg.clone()));
    let srv = LocalApiServer::start(0, hid.clone(), viz.clone(), Arc::new(Mutex::new(cfg.clone())), None)
        .expect("start local API server");
    let base = format!("http://127.0.0.1:{}", srv.port());

    // 1. Missing Bearer token rejected with 401
    let r_unauth = ureq::get(&format!("{base}/api/v1/status")).call();
    assert_eq!(r_unauth.unwrap_err().into_response().unwrap().status(), 401);

    // 2. Authorized GET /api/v1/status returns connected=true, battery_pct=88
    let auth = format!("Bearer {}", cfg.api_token);
    let body: serde_json::Value = ureq::get(&format!("{base}/api/v1/status"))
        .set("Authorization", &auth)
        .call()
        .unwrap()
        .into_json()
        .unwrap();
    assert_eq!(body["connected"], true);
    assert_eq!(body["dormant"], false);
    assert_eq!(body["status"]["battery_pct"], 88);

    // 3. POST /api/v1/osd dispatches 0x0D
    let r_osd = ureq::post(&format!("{base}/api/v1/osd"))
        .set("Authorization", &auth)
        .send_json(json!({
            "style": "bar", "row": "numbers", "level": 60, "rgb": [56, 189, 248], "duration_ms": 1500
        }))
        .unwrap();
    assert_eq!(r_osd.status(), 200);
    assert!(cmds.lock().unwrap().contains(&CMD_SET_OSD_BAR));

    // 4. Malformed JSON -> 400; Oversized payload (>64 KiB) -> 413
    let r_bad = ureq::post(&format!("{base}/api/v1/theme"))
        .set("Authorization", &auth)
        .send_string("{bad json");
    assert_eq!(r_bad.unwrap_err().into_response().unwrap().status(), 400);

    let big = "x".repeat(70 * 1024);
    let r_big = ureq::post(&format!("{base}/api/v1/theme"))
        .set("Authorization", &auth)
        .send_string(&big);
    assert_eq!(r_big.unwrap_err().into_response().unwrap().status(), 413);

    // 5. DFU pause/resume endpoints toggle HidHandle cleanly
    let r_pause = ureq::post(&format!("{base}/api/v1/dfu/pause"))
        .set("Authorization", &auth)
        .call()
        .unwrap();
    assert_eq!(r_pause.status(), 200);
    assert_eq!(hid.connection_state(), ConnectionState::DfuPaused);

    let r_resume = ureq::post(&format!("{base}/api/v1/dfu/resume"))
        .set("Authorization", &auth)
        .call()
        .unwrap();
    assert_eq!(r_resume.status(), 200);

    // 6. Disconnect -> Dormant returns 200 dormant=true on GET and 503 dormant=true on POST write
    present.store(false, Ordering::SeqCst);
    for _ in 0..30 {
        if hid.connection_state() == ConnectionState::Dormant {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }
    let st_dorm: serde_json::Value = ureq::get(&format!("{base}/api/v1/status"))
        .set("Authorization", &auth)
        .call()
        .unwrap()
        .into_json()
        .unwrap();
    assert_eq!(st_dorm["dormant"], true);

    let r_503 = ureq::post(&format!("{base}/api/v1/theme"))
        .set("Authorization", &auth)
        .send_json(json!({ "theme": "night" }));
    assert_eq!(r_503.unwrap_err().into_response().unwrap().status(), 503);

    // 7. Reconnect and verify u64::MAX duration_ms clamps cleanly without overflow panic (Important #1)
    present.store(true, Ordering::SeqCst);
    for _ in 0..30 {
        if hid.connection_state() == ConnectionState::Active {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }
    let r_max_alert = ureq::post(&format!("{base}/api/v1/alert"))
        .set("Authorization", &auth)
        .send_json(json!({ "r": 255, "g": 0, "b": 0, "duration_ms": u64::MAX }))
        .unwrap();
    assert_eq!(r_max_alert.status(), 200);
    let r_max_osd = ureq::post(&format!("{base}/api/v1/osd"))
        .set("Authorization", &auth)
        .send_json(json!({ "style": "bar", "row": "numbers", "level": 50, "rgb": [56, 189, 248], "duration_ms": u64::MAX }))
        .unwrap();
    assert_eq!(r_max_osd.status(), 200);

    srv.shutdown();
    viz.shutdown();
    hid.shutdown();
}
