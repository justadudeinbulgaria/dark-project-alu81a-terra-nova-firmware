// SPDX-License-Identifier: GPL-2.0-or-later
#![cfg_attr(all(not(debug_assertions), target_os = "windows"), windows_subsystem = "windows")]

mod daemon;
mod ipc_client;
mod theme;
mod tray;
mod ui;

use terra_nova_core::config::AppConfig;

use crate::ipc_client::{parse_send_command, DaemonIpcClient};

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let smoke = args.iter().any(|a| a == "--smoke-test");
    let minimized = args.iter().any(|a| a == "--minimized");
    let ui_mode = args.iter().any(|a| a == "--ui");

    if let Some(pos) = args.iter().position(|a| a == "--send") {
        let Some(cmd_str) = args.get(pos + 1) else {
            eprintln!("Usage: terra-nova --send <theme:...|osd:...|alert:...|layer:...|clear>");
            std::process::exit(2);
        };
        let action = match parse_send_command(cmd_str) {
            Ok(a) => a,
            Err(e) => {
                eprintln!("Invalid --send command: {e}");
                std::process::exit(2);
            }
        };
        let cfg = AppConfig::load_or_default(&AppConfig::default_config_path());
        let client = DaemonIpcClient::from_config(&cfg);
        match client.execute_send(&action) {
            Ok(_) => std::process::exit(0),
            Err(e) => {
                eprintln!("Terra Nova daemon error: {e}");
                std::process::exit(1);
            }
        }
    }

    if ui_mode {
        let code = ui::run_ui(smoke);
        std::process::exit(code);
    }

    let code = daemon::run_daemon(minimized, smoke);
    std::process::exit(code);
}
