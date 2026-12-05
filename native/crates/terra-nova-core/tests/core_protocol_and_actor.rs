// SPDX-License-Identifier: GPL-2.0-or-later
use std::collections::HashSet;
use std::sync::{
    atomic::{AtomicBool, AtomicUsize, Ordering},
    Arc, Mutex,
};
use std::time::Duration;

use terra_nova_core::config::AppConfig;
use terra_nova_core::hid_actor::{
    ConnectionState, HidActorConfig, HidCommand, HidError, HidHandle, HidTransport,
};
use terra_nova_core::protocol::*;

#[test]
fn protocol_packets_match_firmware_wire_spec() {
    assert_eq!(VENDOR_ID, 0x342D);
    assert_eq!(DFU_PID, 0xDFA0);
    assert_eq!(RAWHID_USAGE_PAGE, 0xFF60);

    let p_status = build_get_status();
    assert_eq!(p_status.len(), 32);
    assert_eq!(&p_status[..2], &[0xFC, 0x01]);

    let p_theme = build_set_theme(3);
    assert_eq!(&p_theme[..3], &[0xFC, 0x08, 3]);

    let (_, synth) = custom_theme_presets()
        .iter()
        .find(|(n, _)| *n == "synthwave")
        .expect("synthwave preset missing");
    let p_ct = build_set_custom_theme(synth, true);
    assert_eq!(&p_ct[..3], &[0xFC, 0x0B, 1]);
    assert_eq!(&p_ct[3..6], &synth.sun);
    assert_eq!(&p_ct[21..24], &synth.glint);

    // JSON compatibility with Python Qt6 & Web App flat format
    let json = serde_json::to_string(synth).unwrap();
    let parsed: CustomThemePalette = serde_json::from_str(&json).unwrap();
    assert_eq!(&parsed, synth);

    let p_aud = build_audio_pulse(210, true, 7);
    assert_eq!(&p_aud[..5], &[0xFC, 0x0C, 210, 1, 7]);
    assert_eq!(&build_audio_pulse(120, false, 99)[..5], &[0xFC, 0x0C, 120, 0, 0xFF]);

    let p_osd = build_set_osd_bar(&OsdBarRequest {
        style: OsdStyle::Bar,
        row_sel: OsdRow::Numbers,
        level: 65,
        rgb: [56, 189, 248],
        dur_100ms: 15,
        trough: true,
        fade: true,
    });
    assert_eq!(&p_osd[..10], &[0xFC, 0x0D, 0, 1, 65, 56, 189, 248, 15, 0x03]);

    let p_flags = build_set_runtime_flags(&RuntimeFlagsPatch {
        socd_ad: Some(1),
        socd_ws: Some(2),
        debounce_mode: Some(0),
        debounce_ms: Some(3),
        trainer_strict: Some(true),
        rain: Some(true),
    });
    assert_eq!(&p_flags[..8], &[0xFC, 0x04, 1, 2, 0, 3, 2, 2]);
}

#[test]
fn protocol_decodes_status_v3_health_and_layout() {
    let mut raw = [0u8; 32];
    raw[..26].copy_from_slice(&[
        0xFC, 0x01, 2, 0, 6, 88, 1, 1, 0x01 | (1 << 2), 0, 1, 1, 4, 0xFF, 3, 1, 0, 1, 3, 3, 3, 1,
        77, 112, 1, 1,
    ]);
    let st = parse_status_reply(&raw).expect("valid v3 status");
    assert!(st.gaming_mode);
    assert_eq!(st.socd_ad_mode, 1);
    assert!(st.safe_mode);
    assert_eq!(st.seascape_theme, 3);
    assert_eq!(st.wpm_live, 77);
    assert_eq!(st.wpm_peak, 112);
    assert!(st.rain_enabled);
    assert!(st.trainer_strict);

    assert_eq!(TERRA_NOVA_81_LAYOUT.len(), 81);
    let mut seen = HashSet::new();
    for k in TERRA_NOVA_81_LAYOUT {
        assert!(k.row < 6 && k.col < 15);
        assert!(seen.insert((k.row, k.col)), "duplicate key ({},{})", k.row, k.col);
    }
    assert!(fn_shortcut_info(3, 2).unwrap().1.contains("Safe Mode"));
}

#[test]
fn config_roundtrip_and_token_generation() {
    let dir = std::env::temp_dir().join(format!("tn_cfg_test_{}", std::process::id()));
    let path = dir.join("config.json");
    let cfg = AppConfig::load_or_default(&path);
    assert_eq!(cfg.api_token.len(), 32);
    assert_eq!(cfg.api_port, 27182);
    cfg.save(&path).expect("save config");
    let loaded = AppConfig::load_or_default(&path);
    assert_eq!(loaded.api_token, cfg.api_token);
    let _ = std::fs::remove_dir_all(&dir);
}

struct MockTransport {
    present: Arc<AtomicBool>,
    opened: Arc<AtomicBool>,
    exchanges: Arc<AtomicUsize>,
    safe_mode: Arc<AtomicBool>,
}

impl HidTransport for MockTransport {
    fn is_device_present(&mut self) -> bool {
        self.present.load(Ordering::SeqCst)
    }

    fn open(&mut self) -> Result<(), String> {
        if !self.present.load(Ordering::SeqCst) {
            return Err("not present".into());
        }
        self.opened.store(true, Ordering::SeqCst);
        Ok(())
    }

    fn close(&mut self) {
        self.opened.store(false, Ordering::SeqCst);
    }

    fn is_open(&self) -> bool {
        self.opened.load(Ordering::SeqCst)
    }

    fn exchange(&mut self, packet: &[u8; 32]) -> Result<[u8; 32], String> {
        if !self.present.load(Ordering::SeqCst) || !self.opened.load(Ordering::SeqCst) {
            self.opened.store(false, Ordering::SeqCst);
            return Err("disconnected".into());
        }
        self.exchanges.fetch_add(1, Ordering::SeqCst);
        let mut out = [0u8; 32];
        out[0] = packet[0];
        out[1] = packet[1];
        if packet[1] == CMD_GET_STATUS {
            out[5] = 85;
            out[15] = 1;
            out[20] = 5;
            out[21] = if self.safe_mode.load(Ordering::SeqCst) { 1 } else { 0 };
        } else if self.safe_mode.load(Ordering::SeqCst) {
            out[0] = 0xFF;
        } else {
            out[2] = 1;
        }
        Ok(out)
    }
}

#[test]
fn hid_actor_dormant_active_disconnect_and_dfu_pause_lifecycle() {
    let present = Arc::new(AtomicBool::new(false));
    let opened = Arc::new(AtomicBool::new(false));
    let exchanges = Arc::new(AtomicUsize::new(0));
    let safe_mode = Arc::new(AtomicBool::new(false));
    let transitions: Arc<Mutex<Vec<ConnectionState>>> = Arc::new(Mutex::new(Vec::new()));
    let tr_clone = transitions.clone();

    let transport = MockTransport {
        present: present.clone(),
        opened: opened.clone(),
        exchanges: exchanges.clone(),
        safe_mode: safe_mode.clone(),
    };

    let handle = HidHandle::spawn_with_transport(
        transport,
        HidActorConfig {
            dormant_poll_ms: 25,
            active_idle_poll_ms: 30,
            active_ui_poll_ms: 20,
        },
        Box::new(move |st| {
            tr_clone.lock().unwrap().push(st);
        }),
    );

    // 1. Starts Dormant with zero exchanges
    std::thread::sleep(Duration::from_millis(60));
    assert_eq!(handle.connection_state(), ConnectionState::Dormant);
    assert!(!opened.load(Ordering::SeqCst));
    assert!(matches!(
        handle.send_command(HidCommand::SetTheme(1)),
        Err(HidError::Dormant)
    ));

    // 2. Plug keyboard in -> auto-wakes to Active
    present.store(true, Ordering::SeqCst);
    for _ in 0..30 {
        if handle.connection_state() == ConnectionState::Active && handle.latest_status().is_some() {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }
    assert_eq!(handle.connection_state(), ConnectionState::Active);
    assert_eq!(handle.latest_status().unwrap().battery_pct, 85);
    assert!(handle.send_command(HidCommand::SetTheme(1)).is_ok());

    // 3. DFU pause closes HID handle and rejects writes until resume
    handle.pause_for_dfu().expect("pause for dfu");
    assert_eq!(handle.connection_state(), ConnectionState::DfuPaused);
    assert!(!opened.load(Ordering::SeqCst));
    assert!(matches!(
        handle.send_command(HidCommand::SetTheme(0)),
        Err(HidError::DfuPaused)
    ));
    handle.resume_from_dfu();
    for _ in 0..30 {
        if handle.connection_state() == ConnectionState::Active {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }
    assert_eq!(handle.connection_state(), ConnectionState::Active);

    // 4. Unplug keyboard -> immediately drops back to Dormant
    present.store(false, Ordering::SeqCst);
    for _ in 0..30 {
        if handle.connection_state() == ConnectionState::Dormant {
            break;
        }
        std::thread::sleep(Duration::from_millis(15));
    }
    assert_eq!(handle.connection_state(), ConnectionState::Dormant);
    assert!(!opened.load(Ordering::SeqCst));

    handle.shutdown();
    let seen = transitions.lock().unwrap();
    assert!(seen.contains(&ConnectionState::Active));
    assert!(seen.contains(&ConnectionState::DfuPaused));
    assert!(seen.contains(&ConnectionState::Dormant));
}
