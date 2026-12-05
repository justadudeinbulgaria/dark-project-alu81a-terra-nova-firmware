// SPDX-License-Identifier: GPL-2.0-or-later
use std::path::PathBuf;

use terra_nova_core::dfu::*;
use terra_nova_core::manifest::*;

fn make_bin(msp: u32, reset: u32, size: usize) -> Vec<u8> {
    let mut b = vec![0u8; size];
    b[0..4].copy_from_slice(&msp.to_le_bytes());
    b[4..8].copy_from_slice(&reset.to_le_bytes());
    for (i, byte) in b.iter_mut().enumerate().skip(8) {
        *byte = ((i * 37) & 0xFF) as u8;
    }
    b
}

#[test]
fn dfu_rejects_option_bytes_info_pages_and_unsafe_bounds() {
    assert!(assert_safe_flash_range(0x1FFF_F800, 256).is_err()); // Option Bytes!
    assert!(assert_safe_flash_range(0x1FFF_F400, 256).is_err()); // INFO4!
    assert!(assert_safe_flash_range(0x07FF_FF00, 256).is_err()); // Below flash
    assert!(assert_safe_flash_range(0x0802_0000, 256).is_err()); // Above 128 KB ceiling
    assert!(assert_safe_flash_range(0x0800_0010, 256).is_err()); // Unaligned
    assert!(assert_safe_flash_range(0x0800_0000, 71224).is_ok());

    assert!(build_erase_pages_cmd(0x1FFF_F800, 1).is_err());
    assert!(build_program_page_cmd(0x1FFF_F800, &[0xFF; 256]).is_err());
}

#[test]
fn dfu_parses_wb32_chip_id_and_rejects_unknown_chips() {
    let mut reply = [0u8; 16];
    reply[0] = CMD_GET_INFO;
    reply[1] = CMD_BACK_SUCCESS;
    reply[2] = 13;
    reply[3] = 0x04;
    reply[4..8].copy_from_slice(&0x3A50_E980u32.to_le_bytes());
    reply[8..12].copy_from_slice(&(256u32 * 1024).to_le_bytes());
    reply[12..16].copy_from_slice(&(36u32 * 1024).to_le_bytes());
    let info = parse_chip_info_response(&reply).expect("valid WB32 chip info");
    assert_eq!(info.bootloader_version, "0.4");
    assert!(info.wb32_match);
    assert_eq!(info.flash_size, 262_144);
    assert_eq!(info.sram_size, 36_864);

    reply[4..8].copy_from_slice(&0x1234_5678u32.to_le_bytes());
    let bad = parse_chip_info_response(&reply).expect("parse unknown chip");
    assert!(!bad.wb32_match);
}

struct MockDfuTransport {
    flash: Vec<u8>,
    last_resp: Vec<u8>,
    reset_called: bool,
    corrupt_read_once: bool,
}

impl MockDfuTransport {
    fn new(size: usize) -> Self {
        Self {
            flash: vec![0xFFu8; size],
            last_resp: Vec::new(),
            reset_called: false,
            corrupt_read_once: false,
        }
    }
}

impl DfuBulkTransport for MockDfuTransport {
    fn max_packet_out(&self) -> usize {
        64
    }

    fn write_bulk(&mut self, data: &[u8]) -> Result<(), String> {
        if data.is_empty() {
            return Ok(());
        }
        match data[0] {
            CMD_GET_INFO => {
                let mut r = vec![0u8; 16];
                r[0] = CMD_GET_INFO;
                r[1] = CMD_BACK_SUCCESS;
                r[2] = 13;
                r[3] = 0x04;
                r[4..8].copy_from_slice(&0x3A50_E980u32.to_le_bytes());
                r[8..12].copy_from_slice(&(256u32 * 1024).to_le_bytes());
                r[12..16].copy_from_slice(&(36u32 * 1024).to_le_bytes());
                self.last_resp = r;
            }
            CMD_ERASE => {
                let addr = u32::from_le_bytes(data[4..8].try_into().unwrap()) - WB32_FLASH_BASE;
                let pages = u32::from_le_bytes(data[8..12].try_into().unwrap()) as usize;
                let start = addr as usize;
                self.flash[start..start + pages * FLASH_PAGE_SIZE].fill(0xFF);
                self.last_resp = vec![CMD_ERASE, CMD_BACK_SUCCESS];
            }
            CMD_WRITE_PAGE => {
                let addr = u32::from_le_bytes(data[4..8].try_into().unwrap()) - WB32_FLASH_BASE;
                let cnt = u32::from_le_bytes(data[8..12].try_into().unwrap()) as usize;
                let start = addr as usize;
                self.flash[start..start + cnt].copy_from_slice(&data[12..12 + cnt]);
                self.last_resp = vec![CMD_WRITE_PAGE, CMD_BACK_SUCCESS];
            }
            CMD_READ => {
                let addr = u32::from_le_bytes(data[4..8].try_into().unwrap()) - WB32_FLASH_BASE;
                let cnt = u16::from_le_bytes(data[8..10].try_into().unwrap()) as usize;
                let start = addr as usize;
                let mut r = vec![CMD_READ, CMD_BACK_SUCCESS];
                r.extend_from_slice(&self.flash[start..start + cnt]);
                if self.corrupt_read_once {
                    r[2] ^= 0x55;
                    self.corrupt_read_once = false;
                }
                self.last_resp = r;
            }
            CMD_RESET => {
                self.reset_called = true;
                self.last_resp = vec![CMD_RESET, CMD_BACK_SUCCESS];
            }
            c => return Err(format!("unknown cmd 0x{c:02x}")),
        }
        Ok(())
    }

    fn read_bulk(&mut self, max_len: usize) -> Result<Vec<u8>, String> {
        let take = self.last_resp.len().min(max_len);
        Ok(self.last_resp[..take].to_vec())
    }
}

#[test]
fn dfu_mock_flash_verify_reset_and_detects_corrupted_readback() {
    let img = make_bin(0x2000_0400, 0x0800_01B9, 4300); // non-256 multiple exercises tail pad
    let mut dfu = Wb32Dfu::new(MockDfuTransport::new(16384));
    let mut logs = Vec::new();
    dfu.flash_and_verify(&img, true, |_, _| {}, |m| logs.push(m.to_string()))
        .expect("flash and verify");
    assert!(dfu.transport().reset_called);
    assert_eq!(&dfu.transport().flash[..img.len()], &img[..]);

    // Corrupted readback must fail and NOT reset
    let mut bad_t = MockDfuTransport::new(16384);
    bad_t.corrupt_read_once = true;
    let mut bad_dfu = Wb32Dfu::new(bad_t);
    let err = bad_dfu.flash_and_verify(&img, true, |_, _| {}, |_| {});
    assert!(err.is_err());
    assert!(!bad_dfu.transport().reset_called);
}

#[test]
fn manifest_validates_wb32_binary_and_sha256() {
    assert!(validate_wb32_binary(&make_bin(0x2000_0400, 0x0800_01B9, 65536)).valid);
    assert!(!validate_wb32_binary(&make_bin(0x2000_9000, 0x0800_01B9, 65536)).valid);
    assert!(!validate_wb32_binary(&make_bin(0x2000_0400, 0x0800_01B8, 65536)).valid);
    assert!(!validate_wb32_binary(&make_bin(0x2000_0400, 0x0800_01B9, 1024)).valid);
    assert!(!validate_wb32_binary(&make_bin(0x2000_0400, 0x0800_01B9, 130_000)).valid);

    let real_bin = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../../../prebuilt/darkproject_terra_nova_vial.bin");
    if real_bin.exists() {
        let bytes = std::fs::read(&real_bin).unwrap();
        let v = validate_wb32_binary(&bytes);
        assert!(v.valid, "{}", v.message);
        assert_eq!(v.msp, 0x2000_0400);
        assert!(verify_sha256(&bytes, &v.sha256));
        assert!(!verify_sha256(&bytes, "0000000000000000000000000000000000000000000000000000000000000000"));
    }
}
