// SPDX-License-Identifier: GPL-2.0-or-later
//! macOS platform integration (CoreAudio volume/mute, CoreAudio Process Taps 14.2+, NSWorkspace, LaunchAgent).

use std::ffi::{c_char, c_void, CStr};
use std::path::{Path, PathBuf};

use crate::platform::{AudioCaptureGuard, VolumeState};

type TapCallback = extern "C" fn(*const f32, u32, u32, *mut c_void);

extern "C" {
    fn tn_macos_get_volume(out_pct: *mut u8, out_muted: *mut bool) -> bool;
    fn tn_macos_get_frontmost_app(buf: *mut c_char, len: usize) -> bool;
    fn tn_macos_tap_start(
        cb: TapCallback,
        ctx: *mut c_void,
        err_buf: *mut c_char,
        err_len: usize,
    ) -> *mut c_void;
    fn tn_macos_tap_stop(handle: *mut c_void);
    fn tn_macos_daemon_app_init();
    fn tn_macos_daemon_pump(timeout_sec: f64);
}

pub fn daemon_app_init() {
    unsafe { tn_macos_daemon_app_init() };
}

pub fn daemon_pump(timeout_sec: f64) {
    unsafe { tn_macos_daemon_pump(timeout_sec) };
}

pub fn get_system_volume() -> Option<VolumeState> {
    let mut pct = 0u8;
    let mut muted = false;
    let ok = unsafe { tn_macos_get_volume(&mut pct, &mut muted) };
    ok.then_some(VolumeState { pct, muted })
}

pub fn get_foreground_app() -> Option<String> {
    let mut buf = [0i8; 256];
    let ok = unsafe { tn_macos_get_frontmost_app(buf.as_mut_ptr() as *mut c_char, buf.len()) };
    if !ok {
        return None;
    }
    let cstr = unsafe { CStr::from_ptr(buf.as_ptr() as *const c_char) };
    cstr.to_str().ok().map(|s| s.to_string()).filter(|s| !s.is_empty())
}

pub fn os_media_session_title() -> Option<String> {
    // Apple entitlement-locked MediaRemote on macOS 15.4+; media flashes remain supported via Local API.
    None
}

pub fn detect_steam_roots() -> Vec<PathBuf> {
    let mut roots = Vec::new();
    if let Ok(home) = std::env::var("HOME") {
        let p = PathBuf::from(home).join("Library/Application Support/Steam");
        if p.exists() {
            roots.push(p);
        }
    }
    roots
}

fn launch_agent_path() -> Option<PathBuf> {
    let home = std::env::var("HOME").ok()?;
    Some(PathBuf::from(home).join("Library/LaunchAgents/io.terranova.daemon.plist"))
}

pub fn is_launch_at_login_enabled() -> bool {
    launch_agent_path().map(|p| p.exists()).unwrap_or(false)
}

pub fn set_launch_at_login(enabled: bool, exe_path: &Path) -> Result<(), String> {
    let path = launch_agent_path().ok_or_else(|| "HOME not set".to_string())?;
    if !enabled {
        if path.exists() {
            std::fs::remove_file(&path).map_err(|e| e.to_string())?;
        }
        return Ok(());
    }
    if let Some(parent) = path.parent() {
        std::fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    }
    let exe_str = exe_path.to_string_lossy();
    let plist = format!(
        r#"<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>io.terranova.daemon</string>
    <key>ProgramArguments</key>
    <array>
        <string>{exe_str}</string>
        <string>--minimized</string>
    </array>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <false/>
</dict>
</plist>
"#
    );
    std::fs::write(&path, plist).map_err(|e| e.to_string())
}

struct TapContext {
    cb: Box<dyn FnMut(&[f32], u32) + Send>,
}

extern "C" fn tap_trampoline(samples: *const f32, count: u32, sample_rate: u32, ctx: *mut c_void) {
    if samples.is_null() || ctx.is_null() || count == 0 {
        return;
    }
    let slice = unsafe { std::slice::from_raw_parts(samples, count as usize) };
    let tc = unsafe { &mut *(ctx as *mut TapContext) };
    (tc.cb)(slice, sample_rate);
}

struct MacOsTapGuard {
    handle: *mut c_void,
    ctx_ptr: *mut TapContext,
}

unsafe impl Send for MacOsTapGuard {}

impl Drop for MacOsTapGuard {
    fn drop(&mut self) {
        unsafe {
            tn_macos_tap_stop(self.handle);
            let _ = Box::from_raw(self.ctx_ptr);
        }
    }
}

pub fn start_system_loopback(
    on_samples: Box<dyn FnMut(&[f32], u32) + Send>,
) -> Result<AudioCaptureGuard, String> {
    let ctx = Box::new(TapContext { cb: on_samples });
    let ctx_ptr = Box::into_raw(ctx);
    let mut err_buf = [0i8; 256];
    let handle = unsafe {
        tn_macos_tap_start(
            tap_trampoline,
            ctx_ptr as *mut c_void,
            err_buf.as_mut_ptr() as *mut c_char,
            err_buf.len(),
        )
    };
    if handle.is_null() {
        unsafe {
            let _ = Box::from_raw(ctx_ptr);
        }
        let msg = unsafe { CStr::from_ptr(err_buf.as_ptr() as *const c_char) }
            .to_string_lossy()
            .into_owned();
        return Err(if msg.is_empty() {
            "Failed to start macOS CoreAudio Process Tap".into()
        } else {
            msg
        });
    }
    Ok(AudioCaptureGuard::from_drop(Box::new(MacOsTapGuard {
        handle,
        ctx_ptr,
    })))
}
