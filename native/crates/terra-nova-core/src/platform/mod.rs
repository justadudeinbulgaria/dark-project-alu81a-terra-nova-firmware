// SPDX-License-Identifier: GPL-2.0-or-later
//! Cross-OS platform abstraction layer (macOS / Windows / Linux).

use std::path::{Path, PathBuf};

use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use serde::{Deserialize, Serialize};

#[cfg(target_os = "macos")]
mod macos;
#[cfg(target_os = "windows")]
mod windows;
#[cfg(target_os = "linux")]
mod linux;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct VolumeState {
    pub pct: u8,
    pub muted: bool,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AudioSourceInfo {
    pub id: String,
    pub name: String,
    pub is_loopback: bool,
}

pub struct AudioCaptureGuard {
    _inner: Box<dyn Send>,
}

impl AudioCaptureGuard {
    pub fn from_drop(inner: Box<dyn Send>) -> Self {
        Self { _inner: inner }
    }
}

#[allow(dead_code)]
struct CpalStreamHolder(cpal::Stream);
// SAFETY: Stream is dropped cleanly on the owner thread when capture stops; never accessed concurrently.
unsafe impl Send for CpalStreamHolder {}

pub fn os_id() -> &'static str {
    if cfg!(target_os = "macos") {
        "macos"
    } else if cfg!(target_os = "windows") {
        "windows"
    } else {
        "linux"
    }
}

#[cfg(target_os = "macos")]
pub fn macos_daemon_init() {
    macos::daemon_app_init();
}

#[cfg(target_os = "macos")]
pub fn macos_daemon_pump(timeout_sec: f64) {
    macos::daemon_pump(timeout_sec);
}

pub fn get_system_volume() -> Option<VolumeState> {
    #[cfg(target_os = "macos")]
    {
        macos::get_system_volume()
    }
    #[cfg(target_os = "windows")]
    {
        windows::get_system_volume()
    }
    #[cfg(target_os = "linux")]
    {
        linux::get_system_volume()
    }
    #[cfg(not(any(target_os = "macos", target_os = "windows", target_os = "linux")))]
    {
        None
    }
}

pub fn get_foreground_app() -> Option<String> {
    #[cfg(target_os = "macos")]
    {
        macos::get_foreground_app()
    }
    #[cfg(target_os = "windows")]
    {
        windows::get_foreground_app()
    }
    #[cfg(target_os = "linux")]
    {
        linux::get_foreground_app()
    }
    #[cfg(not(any(target_os = "macos", target_os = "windows", target_os = "linux")))]
    {
        None
    }
}

pub fn os_media_session_title() -> Option<String> {
    #[cfg(target_os = "macos")]
    {
        macos::os_media_session_title()
    }
    #[cfg(target_os = "windows")]
    {
        windows::os_media_session_title()
    }
    #[cfg(target_os = "linux")]
    {
        linux::os_media_session_title()
    }
    #[cfg(not(any(target_os = "macos", target_os = "windows", target_os = "linux")))]
    {
        None
    }
}

pub fn detect_steam_roots() -> Vec<PathBuf> {
    #[cfg(target_os = "macos")]
    {
        macos::detect_steam_roots()
    }
    #[cfg(target_os = "windows")]
    {
        windows::detect_steam_roots()
    }
    #[cfg(target_os = "linux")]
    {
        linux::detect_steam_roots()
    }
    #[cfg(not(any(target_os = "macos", target_os = "windows", target_os = "linux")))]
    {
        Vec::new()
    }
}

pub fn is_launch_at_login_enabled() -> bool {
    #[cfg(target_os = "macos")]
    {
        macos::is_launch_at_login_enabled()
    }
    #[cfg(target_os = "windows")]
    {
        windows::is_launch_at_login_enabled()
    }
    #[cfg(target_os = "linux")]
    {
        linux::is_launch_at_login_enabled()
    }
    #[cfg(not(any(target_os = "macos", target_os = "windows", target_os = "linux")))]
    {
        false
    }
}

pub fn set_launch_at_login(enabled: bool, exe_path: &Path) -> Result<(), String> {
    #[cfg(target_os = "macos")]
    {
        macos::set_launch_at_login(enabled, exe_path)
    }
    #[cfg(target_os = "windows")]
    {
        windows::set_launch_at_login(enabled, exe_path)
    }
    #[cfg(target_os = "linux")]
    {
        linux::set_launch_at_login(enabled, exe_path)
    }
    #[cfg(not(any(target_os = "macos", target_os = "windows", target_os = "linux")))]
    {
        let _ = (enabled, exe_path);
        Err("Unsupported OS".into())
    }
}

pub fn list_audio_sources() -> Vec<AudioSourceInfo> {
    let mut out = vec![AudioSourceInfo {
        id: "system_loopback".into(),
        name: if cfg!(target_os = "macos") {
            "System Audio (macOS CoreAudio Process Tap)".into()
        } else if cfg!(target_os = "windows") {
            "System Audio (Windows WASAPI Loopback)".into()
        } else {
            "System Audio (PipeWire / PulseAudio Monitor)".into()
        },
        is_loopback: true,
    }];

    let host = cpal::default_host();
    if let Ok(devs) = host.input_devices() {
        for dev in devs {
            if let Ok(name) = dev.name() {
                let is_lb = name.to_ascii_lowercase().contains("monitor")
                    || name.to_ascii_lowercase().contains("blackhole")
                    || name.to_ascii_lowercase().contains("loopback");
                out.push(AudioSourceInfo {
                    id: format!("input:{name}"),
                    name,
                    is_loopback: is_lb,
                });
            }
        }
    }
    out
}

fn open_cpal_device_stream(
    dev: cpal::Device,
    cfg: cpal::StreamConfig,
    sample_format: cpal::SampleFormat,
    mut on_samples: Box<dyn FnMut(&[f32], u32) + Send>,
) -> Result<AudioCaptureGuard, String> {
    let channels = cfg.channels as usize;
    let sr = cfg.sample_rate.0;
    let err_fn = |_| {};
    let stream = match sample_format {
        cpal::SampleFormat::F32 => dev
            .build_input_stream(
                &cfg,
                move |data: &[f32], _| {
                    let mono: Vec<f32> = data
                        .chunks(channels.max(1))
                        .map(|f| f.iter().sum::<f32>() / (f.len() as f32))
                        .collect();
                    on_samples(&mono, sr);
                },
                err_fn,
                None,
            )
            .map_err(|e| format!("cpal f32 input stream failed: {e}"))?,
        cpal::SampleFormat::I16 => dev
            .build_input_stream(
                &cfg,
                move |data: &[i16], _| {
                    let mono: Vec<f32> = data
                        .chunks(channels.max(1))
                        .map(|f| {
                            f.iter().map(|&s| (s as f32) / 32768.0).sum::<f32>() / (f.len() as f32)
                        })
                        .collect();
                    on_samples(&mono, sr);
                },
                err_fn,
                None,
            )
            .map_err(|e| format!("cpal i16 input stream failed: {e}"))?,
        cpal::SampleFormat::U16 => dev
            .build_input_stream(
                &cfg,
                move |data: &[u16], _| {
                    let mono: Vec<f32> = data
                        .chunks(channels.max(1))
                        .map(|f| {
                            f.iter()
                                .map(|&s| ((s as f32) - 32768.0) / 32768.0)
                                .sum::<f32>()
                                / (f.len() as f32)
                        })
                        .collect();
                    on_samples(&mono, sr);
                },
                err_fn,
                None,
            )
            .map_err(|e| format!("cpal u16 input stream failed: {e}"))?,
        other => return Err(format!("Unsupported audio sample format: {other:?}")),
    };
    stream.play().map_err(|e| format!("Audio stream play failed: {e}"))?;
    Ok(AudioCaptureGuard::from_drop(Box::new(CpalStreamHolder(stream))))
}

#[cfg(target_os = "windows")]
pub(crate) fn start_cpal_wasapi_loopback(
    on_samples: Box<dyn FnMut(&[f32], u32) + Send>,
) -> Result<AudioCaptureGuard, String> {
    let host = cpal::default_host();
    let dev = host
        .default_output_device()
        .ok_or_else(|| "No Windows default output device for WASAPI loopback".to_string())?;
    let sup = dev
        .default_output_config()
        .map_err(|e| format!("WASAPI output config error: {e}"))?;
    open_cpal_device_stream(dev, sup.config(), sup.sample_format(), on_samples)
}

#[cfg(target_os = "linux")]
pub(crate) fn start_cpal_linux_monitor(
    on_samples: Box<dyn FnMut(&[f32], u32) + Send>,
) -> Result<AudioCaptureGuard, String> {
    let host = cpal::default_host();
    let dev = host
        .input_devices()
        .ok()
        .and_then(|mut it| {
            it.find(|d| {
                d.name()
                    .map(|n| {
                        let l = n.to_ascii_lowercase();
                        l.contains("monitor") || l.contains("pipewire") || l.contains("pulse")
                    })
                    .unwrap_or(false)
            })
        })
        .or_else(|| host.default_input_device())
        .ok_or_else(|| "No PipeWire/PulseAudio monitor or input device found".to_string())?;
    let sup = dev
        .default_input_config()
        .map_err(|e| format!("Linux input config error: {e}"))?;
    open_cpal_device_stream(dev, sup.config(), sup.sample_format(), on_samples)
}

pub fn start_system_audio_capture(
    source_id: &str,
    on_samples: Box<dyn FnMut(&[f32], u32) + Send>,
) -> Result<AudioCaptureGuard, String> {
    if source_id == "system_loopback" || source_id.is_empty() {
        #[cfg(target_os = "macos")]
        {
            return macos::start_system_loopback(on_samples);
        }
        #[cfg(target_os = "windows")]
        {
            return windows::start_system_loopback(on_samples);
        }
        #[cfg(target_os = "linux")]
        {
            return linux::start_system_loopback(on_samples);
        }
    }

    let wanted = source_id.strip_prefix("input:").unwrap_or(source_id);
    let host = cpal::default_host();
    let dev = host
        .input_devices()
        .ok()
        .and_then(|mut it| it.find(|d| d.name().ok().as_deref() == Some(wanted)))
        .or_else(|| host.default_input_device())
        .ok_or_else(|| format!("Audio input device '{wanted}' not found"))?;
    let sup = dev
        .default_input_config()
        .map_err(|e| format!("Audio input config error: {e}"))?;
    open_cpal_device_stream(dev, sup.config(), sup.sample_format(), on_samples)
}
