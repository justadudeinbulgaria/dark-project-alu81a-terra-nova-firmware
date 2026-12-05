// SPDX-License-Identifier: GPL-2.0-or-later
//! Native USB WB32FQ95 ROM DFU Flasher (0x342D:0xDFA0, Bulk EP1 OUT/IN via vendored rusb/libusb).
//!
//! Safety invariants:
//! - Strictly verifies WB32FQ95 Chip ID ((chip_id & 0x3FFF) == 0x2980) before any erase/write.
//! - Strictly enforces address bounds [0x08000000, 0x08020000) — Option Bytes (0x1FFFF800) and
//!   INFO4/5/6 pages are unconditionally rejected.
//! - Verifies every 256-byte page via readback before issuing a separate CMD_RESET (0x83).

use std::time::Duration;

use serde::{Deserialize, Serialize};

use crate::manifest::validate_wb32_binary;
use crate::protocol::{DFU_PID, VENDOR_ID};

pub const WB32_FLASH_BASE: u32 = 0x0800_0000;
pub const WB32_FLASH_MAX_END: u32 = 0x0802_0000;
pub const FLASH_PAGE_SIZE: usize = 256;

pub const CMD_GET_INFO: u8 = 0x01;
pub const CMD_ERASE: u8 = 0x5E;
pub const CMD_WRITE_PAGE: u8 = 0x6A;
pub const CMD_READ: u8 = 0x72;
pub const CMD_RESET: u8 = 0x83;
pub const CMD_BACK_SUCCESS: u8 = 0xAA;

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct Wb32ChipInfo {
    pub bootloader_version: String,
    pub chip_id: u32,
    pub flash_size: u32,
    pub sram_size: u32,
    pub wb32_match: bool,
}

pub fn assert_safe_flash_range(addr: u32, len: usize) -> Result<(), String> {
    if addr < WB32_FLASH_BASE {
        return Err(format!("Refusing unsafe address 0x{addr:08X} below WB32 flash base"));
    }
    if (addr as usize) % FLASH_PAGE_SIZE != 0 {
        return Err(format!("Address 0x{addr:08X} is not 256-byte page aligned"));
    }
    let end = (addr as u64) + (len as u64);
    if end > WB32_FLASH_MAX_END as u64 {
        return Err(format!(
            "Refusing flash range 0x{addr:08X}..0x{end:08X} exceeding 128 KB target ceiling (Option Bytes & INFO pages protected)"
        ));
    }
    Ok(())
}

pub fn build_get_info_cmd() -> Vec<u8> {
    vec![CMD_GET_INFO, 0x00, 0x00, 0x00]
}

pub fn build_erase_pages_cmd(addr: u32, page_count: u32) -> Result<Vec<u8>, String> {
    assert_safe_flash_range(addr, (page_count as usize) * FLASH_PAGE_SIZE)?;
    let mut cmd = Vec::with_capacity(12);
    cmd.extend_from_slice(&[CMD_ERASE, 0x00, 0x00, 0x00]);
    cmd.extend_from_slice(&addr.to_le_bytes());
    cmd.extend_from_slice(&page_count.to_le_bytes());
    Ok(cmd)
}

pub fn build_program_page_cmd(addr: u32, page_data: &[u8]) -> Result<Vec<u8>, String> {
    if page_data.len() != FLASH_PAGE_SIZE {
        return Err(format!("Program page must be {FLASH_PAGE_SIZE} bytes"));
    }
    assert_safe_flash_range(addr, FLASH_PAGE_SIZE)?;
    let mut cmd = Vec::with_capacity(12 + FLASH_PAGE_SIZE);
    cmd.extend_from_slice(&[CMD_WRITE_PAGE, 0x00, 0x00, 0x00]);
    cmd.extend_from_slice(&addr.to_le_bytes());
    cmd.extend_from_slice(&(FLASH_PAGE_SIZE as u32).to_le_bytes());
    cmd.extend_from_slice(page_data);
    Ok(cmd)
}

pub fn build_read_cmd(addr: u32, count: u16) -> Result<Vec<u8>, String> {
    if addr < WB32_FLASH_BASE || (addr as u64) + (count as u64) > WB32_FLASH_MAX_END as u64 {
        return Err(format!("Refusing read range 0x{addr:08X} + {count}"));
    }
    let mut cmd = Vec::with_capacity(10);
    cmd.extend_from_slice(&[CMD_READ, 0x00, 0x00, 0x00]);
    cmd.extend_from_slice(&addr.to_le_bytes());
    cmd.extend_from_slice(&count.to_le_bytes());
    Ok(cmd)
}

pub fn build_reset_cmd(delay_ms: u32) -> Vec<u8> {
    let mut cmd = Vec::with_capacity(8);
    cmd.extend_from_slice(&[CMD_RESET, 0x00, 0x00, 0x00]);
    cmd.extend_from_slice(&delay_ms.to_le_bytes());
    cmd
}

pub fn parse_chip_info_response(resp: &[u8]) -> Result<Wb32ChipInfo, String> {
    if resp.len() < 16 || resp[0] != CMD_GET_INFO || resp[1] != CMD_BACK_SUCCESS {
        return Err("Invalid WB32 DFU GET_INFO response".into());
    }
    let ver_b = resp[3];
    let bootloader_version = format!("{}.{}", (ver_b >> 4) & 0x0F, ver_b & 0x0F);
    let chip_id = u32::from_le_bytes(resp[4..8].try_into().unwrap());
    let flash_size = u32::from_le_bytes(resp[8..12].try_into().unwrap());
    let sram_size = u32::from_le_bytes(resp[12..16].try_into().unwrap());
    let wb32_match = (chip_id & 0x3FFF) == 0x2980;
    Ok(Wb32ChipInfo {
        bootloader_version,
        chip_id,
        flash_size,
        sram_size,
        wb32_match,
    })
}

pub trait DfuBulkTransport {
    fn max_packet_out(&self) -> usize;
    fn write_bulk(&mut self, data: &[u8]) -> Result<(), String>;
    fn read_bulk(&mut self, max_len: usize) -> Result<Vec<u8>, String>;
}

pub struct RusbDfuTransport {
    handle: rusb::DeviceHandle<rusb::GlobalContext>,
    iface: u8,
    ep_out: u8,
    ep_in: u8,
    max_pkt_out: usize,
}

impl RusbDfuTransport {
    pub fn open_wb32_dfu() -> Result<Self, String> {
        let devices = rusb::devices().map_err(|e| format!("USB enumerate error: {e}"))?;
        for dev in devices.iter() {
            let desc = match dev.device_descriptor() {
                Ok(d) => d,
                Err(_) => continue,
            };
            if desc.vendor_id() != VENDOR_ID || desc.product_id() != DFU_PID {
                continue;
            }
            let cfg = dev
                .active_config_descriptor()
                .map_err(|e| format!("USB config descriptor error: {e}"))?;
            let mut found = None;
            for iface in cfg.interfaces() {
                for idesc in iface.descriptors() {
                    let mut ep_out = None;
                    let mut ep_in = None;
                    let mut max_out = 64usize;
                    for ep in idesc.endpoint_descriptors() {
                        if ep.transfer_type() == rusb::TransferType::Bulk {
                            match ep.direction() {
                                rusb::Direction::Out => {
                                    ep_out = Some(ep.address());
                                    max_out = ep.max_packet_size() as usize;
                                }
                                rusb::Direction::In => {
                                    ep_in = Some(ep.address());
                                }
                            }
                        }
                    }
                    if let (Some(o), Some(i)) = (ep_out, ep_in) {
                        found = Some((iface.number(), o, i, max_out.max(8)));
                        break;
                    }
                }
                if found.is_some() {
                    break;
                }
            }
            let (iface, ep_out, ep_in, max_pkt_out) =
                found.ok_or_else(|| "WB32 DFU bulk endpoints not found".to_string())?;
            let handle = dev.open().map_err(|e| {
                format!("Failed to open WB32 DFU (0x342D:0xDFA0): {e} (Windows: bind WinUSB via Zadig; Linux: install 99-terra-nova.rules)")
            })?;
            let _ = handle.set_auto_detach_kernel_driver(true);
            handle
                .claim_interface(iface)
                .map_err(|e| format!("Failed to claim WB32 DFU interface: {e}"))?;
            return Ok(Self {
                handle,
                iface,
                ep_out,
                ep_in,
                max_pkt_out,
            });
        }
        Err("No WB32 DFU device (0x342D:0xDFA0) found. Hold Fn + Backspace for 1.5 s (or replug USB-C holding Esc).".into())
    }
}

impl Drop for RusbDfuTransport {
    fn drop(&mut self) {
        let _ = self.handle.release_interface(self.iface);
    }
}

impl DfuBulkTransport for RusbDfuTransport {
    fn max_packet_out(&self) -> usize {
        self.max_pkt_out
    }

    fn write_bulk(&mut self, data: &[u8]) -> Result<(), String> {
        let mut offset = 0;
        let timeout = Duration::from_millis(4000);
        if data.is_empty() {
            self.handle
                .write_bulk(self.ep_out, &[], timeout)
                .map_err(|e| format!("USB ZLP write failed: {e}"))?;
            return Ok(());
        }
        while offset < data.len() {
            let n = self
                .handle
                .write_bulk(self.ep_out, &data[offset..], timeout)
                .map_err(|e| format!("USB bulk write failed: {e}"))?;
            if n == 0 {
                return Err("USB bulk write returned 0 bytes".into());
            }
            offset += n;
        }
        Ok(())
    }

    fn read_bulk(&mut self, max_len: usize) -> Result<Vec<u8>, String> {
        let mut buf = vec![0u8; max_len.max(64)];
        let n = self
            .handle
            .read_bulk(self.ep_in, &mut buf, Duration::from_millis(4000))
            .map_err(|e| format!("USB bulk read failed: {e}"))?;
        buf.truncate(n);
        Ok(buf)
    }
}

pub struct Wb32Dfu<T: DfuBulkTransport> {
    transport: T,
}

impl Wb32Dfu<RusbDfuTransport> {
    pub fn open_usb() -> Result<Self, String> {
        Ok(Self::new(RusbDfuTransport::open_wb32_dfu()?))
    }
}

impl<T: DfuBulkTransport> Wb32Dfu<T> {
    pub fn new(transport: T) -> Self {
        Self { transport }
    }

    pub fn transport(&self) -> &T {
        &self.transport
    }

    fn send_cmd(&mut self, cmd: &[u8], expected_read: usize) -> Result<Vec<u8>, String> {
        self.transport.write_bulk(cmd)?;
        if !cmd.is_empty() && cmd.len() % self.transport.max_packet_out() == 0 {
            self.transport.write_bulk(&[])?;
        }
        self.transport.read_bulk(expected_read.max(64))
    }

    pub fn get_chip_info(&mut self) -> Result<Wb32ChipInfo, String> {
        let resp = self.send_cmd(&build_get_info_cmd(), 64)?;
        parse_chip_info_response(&resp)
    }

    pub fn read_flash<F>(&mut self, addr: u32, len: usize, mut on_progress: F) -> Result<Vec<u8>, String>
    where
        F: FnMut(usize, usize),
    {
        if addr < WB32_FLASH_BASE || (addr as u64) + (len as u64) > WB32_FLASH_MAX_END as u64 {
            return Err("Requested backup range exceeds safe 128 KB flash window".into());
        }
        let mut out = Vec::with_capacity(len);
        let mut offset = 0usize;
        while offset < len {
            let chunk = (len - offset).min(FLASH_PAGE_SIZE);
            let cmd = build_read_cmd(addr + offset as u32, chunk as u16)?;
            let resp = self.send_cmd(&cmd, chunk + 16)?;
            if resp.len() < 2 + chunk || resp[0] != CMD_READ || resp[1] != CMD_BACK_SUCCESS {
                return Err(format!("Flash read failed at 0x{:08X}", addr + offset as u32));
            }
            out.extend_from_slice(&resp[2..2 + chunk]);
            offset += chunk;
            on_progress(offset, len);
        }
        Ok(out)
    }

    pub fn reset_device(&mut self, delay_ms: u32) -> Result<(), String> {
        let cmd = build_reset_cmd(delay_ms);
        let _ = self.send_cmd(&cmd, 16);
        Ok(())
    }

    pub fn flash_and_verify<P, L>(
        &mut self,
        image: &[u8],
        auto_reset: bool,
        mut on_progress: P,
        mut on_log: L,
    ) -> Result<(), String>
    where
        P: FnMut(usize, usize),
        L: FnMut(&str),
    {
        let val = validate_wb32_binary(image);
        if !val.valid {
            return Err(format!("Pre-flash validation rejected binary: {}", val.message));
        }

        let info = self.get_chip_info()?;
        if !info.wb32_match {
            return Err(format!(
                "Chip ID 0x{:08X} does not match WB32FQ95 (0x2980 mask). Aborting flash.",
                info.chip_id
            ));
        }
        on_log(&format!(
            "Verified WB32FQ95 (Chip 0x{:08X}, Bootloader v{}, Flash {} KB)",
            info.chip_id,
            info.bootloader_version,
            info.flash_size >> 10
        ));

        let total_pages = image.len().div_ceil(FLASH_PAGE_SIZE);
        assert_safe_flash_range(WB32_FLASH_BASE, total_pages * FLASH_PAGE_SIZE)?;

        on_log(&format!("Erasing {total_pages} pages ({} B)...", total_pages * FLASH_PAGE_SIZE));
        let erase_cmd = build_erase_pages_cmd(WB32_FLASH_BASE, total_pages as u32)?;
        let erase_resp = self.send_cmd(&erase_cmd, 16)?;
        if erase_resp.len() < 2 || erase_resp[0] != CMD_ERASE || erase_resp[1] != CMD_BACK_SUCCESS {
            return Err("Flash erase command failed".into());
        }

        on_log("Programming and verifying each 256-byte page...");
        for page in 0..total_pages {
            let addr = WB32_FLASH_BASE + (page * FLASH_PAGE_SIZE) as u32;
            let start = page * FLASH_PAGE_SIZE;
            let end = (start + FLASH_PAGE_SIZE).min(image.len());
            let mut page_buf = [0xFFu8; FLASH_PAGE_SIZE];
            page_buf[..end - start].copy_from_slice(&image[start..end]);

            let prog_cmd = build_program_page_cmd(addr, &page_buf)?;
            let prog_resp = self.send_cmd(&prog_cmd, 16)?;
            if prog_resp.len() < 2
                || prog_resp[0] != CMD_WRITE_PAGE
                || prog_resp[1] != CMD_BACK_SUCCESS
            {
                return Err(format!("Page write failed at 0x{addr:08X}"));
            }

            let read_cmd = build_read_cmd(addr, FLASH_PAGE_SIZE as u16)?;
            let read_resp = self.send_cmd(&read_cmd, FLASH_PAGE_SIZE + 16)?;
            if read_resp.len() < 2 + FLASH_PAGE_SIZE
                || read_resp[0] != CMD_READ
                || read_resp[1] != CMD_BACK_SUCCESS
            {
                return Err(format!("Page readback failed at 0x{addr:08X}"));
            }
            if &read_resp[2..2 + FLASH_PAGE_SIZE] != &page_buf[..] {
                return Err(format!(
                    "Verification MISMATCH at 0x{addr:08X}! Skipping reset so device stays safely in DFU."
                ));
            }
            on_progress(page + 1, total_pages);
        }

        on_log(&format!(
            "All {total_pages} pages ({} B) programmed & byte-for-byte verified!",
            image.len()
        ));
        if auto_reset {
            on_log("Sending separate WB32 DFU RESET command...");
            self.reset_device(1000)?;
            on_log("Reset complete — keyboard rebooting.");
        }
        Ok(())
    }
}
