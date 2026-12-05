// SPDX-License-Identifier: GPL-2.0-or-later
//! Cortex-M3 WB32FQ95 binary pre-flash validator & official release manifest verifier.

use std::io::Read;
use std::time::Duration;

use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};

pub const DEFAULT_PAGES_BASE_URL: &str =
    "https://justadudeinbulgaria.github.io/dark-project-alu81a-terra-nova-firmware";

const MIN_BIN_SIZE: usize = 4 * 1024;
const MAX_BIN_SIZE: usize = 126_976; // 124 KB max (4 KB safety margin below 128 KB, matching Python/Web)
const SRAM_BASE: u32 = 0x2000_0000;
const SRAM_LIMIT: u32 = 0x2000_7000;
const FLASH_BASE: u32 = 0x0800_0000;
const FLASH_LIMIT: u32 = 0x0802_0000;

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct FirmwareValidation {
    pub valid: bool,
    pub size_bytes: usize,
    pub msp: u32,
    pub reset_handler: u32,
    pub sha256: String,
    pub message: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ReleaseEntry {
    pub tag: String,
    pub date: String,
    pub latest: bool,
    pub path: String,
    pub size: usize,
    pub sha256: String,
    pub notes: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ReleaseManifest {
    pub model: String,
    pub usb_vid_pid: String,
    pub dfu_vid_pid: String,
    pub releases: Vec<ReleaseEntry>,
}

pub fn sha256_hex(bytes: &[u8]) -> String {
    let mut h = Sha256::new();
    h.update(bytes);
    h.finalize().iter().map(|b| format!("{b:02x}")).collect()
}

pub fn verify_sha256(bytes: &[u8], expected_hex: &str) -> bool {
    sha256_hex(bytes).eq_ignore_ascii_case(expected_hex.trim())
}

pub fn validate_wb32_binary(bytes: &[u8]) -> FirmwareValidation {
    let sha = sha256_hex(bytes);
    let size = bytes.len();
    if !(MIN_BIN_SIZE..=MAX_BIN_SIZE).contains(&size) {
        return FirmwareValidation {
            valid: false,
            size_bytes: size,
            msp: 0,
            reset_handler: 0,
            sha256: sha,
            message: format!("Size {size} B outside safe WB32 range ({MIN_BIN_SIZE}..={MAX_BIN_SIZE} B)"),
        };
    }
    let msp = u32::from_le_bytes(bytes[0..4].try_into().unwrap());
    let reset = u32::from_le_bytes(bytes[4..8].try_into().unwrap());

    if msp < SRAM_BASE || msp > SRAM_LIMIT || (msp & 0x3) != 0 {
        return FirmwareValidation {
            valid: false,
            size_bytes: size,
            msp,
            reset_handler: reset,
            sha256: sha,
            message: format!("Invalid Cortex-M3 initial MSP 0x{msp:08X} (must be 4-byte aligned in WB32 SRAM)"),
        };
    }
    if (reset & 1) == 0 || reset < FLASH_BASE || reset >= FLASH_LIMIT {
        return FirmwareValidation {
            valid: false,
            size_bytes: size,
            msp,
            reset_handler: reset,
            sha256: sha,
            message: format!("Invalid Cortex-M3 Thumb Reset Handler 0x{reset:08X}"),
        };
    }

    FirmwareValidation {
        valid: true,
        size_bytes: size,
        msp,
        reset_handler: reset,
        sha256: sha,
        message: format!(
            "Valid WB32FQ95 binary ({size} B, MSP=0x{msp:08X}, Reset=0x{reset:08X})"
        ),
    }
}

pub fn fetch_release_manifest(base_url: &str) -> Result<ReleaseManifest, String> {
    let url = format!("{}/firmware/manifest.json", base_url.trim_end_matches('/'));
    let agent = ureq::AgentBuilder::new()
        .timeout(Duration::from_secs(12))
        .build();
    let resp = agent
        .get(&url)
        .call()
        .map_err(|e| format!("Failed to fetch release manifest: {e}"))?;
    resp.into_json::<ReleaseManifest>()
        .map_err(|e| format!("Invalid manifest JSON: {e}"))
}

pub fn download_and_verify_release(base_url: &str, entry: &ReleaseEntry) -> Result<Vec<u8>, String> {
    let url = format!(
        "{}/{}",
        base_url.trim_end_matches('/'),
        entry.path.trim_start_matches('/')
    );
    let agent = ureq::AgentBuilder::new()
        .timeout(Duration::from_secs(20))
        .build();
    let resp = agent
        .get(&url)
        .call()
        .map_err(|e| format!("Failed to download {}: {e}", entry.tag))?;
    let mut bytes = Vec::with_capacity(entry.size.min(MAX_BIN_SIZE));
    resp.into_reader()
        .take((MAX_BIN_SIZE + 1) as u64)
        .read_to_end(&mut bytes)
        .map_err(|e| format!("Read error: {e}"))?;
    if !verify_sha256(&bytes, &entry.sha256) {
        return Err(format!(
            "SHA-256 verification FAILED for {}! Expected {}, got {}",
            entry.tag,
            entry.sha256,
            sha256_hex(&bytes)
        ));
    }
    let val = validate_wb32_binary(&bytes);
    if !val.valid {
        return Err(val.message);
    }
    Ok(bytes)
}
