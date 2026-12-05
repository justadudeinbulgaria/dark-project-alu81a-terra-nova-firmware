// SPDX-License-Identifier: GPL-2.0-or-later
use terra_nova_app::ipc_client::{parse_send_command, DaemonIpcClient, SendAction};

#[test]
fn send_cli_parses_all_ghub_macro_recipes() {
    assert_eq!(
        parse_send_command("theme:synthwave").unwrap(),
        SendAction::Theme("synthwave".into())
    );
    assert_eq!(
        parse_send_command("layer:4").unwrap(),
        SendAction::Layer(Some(4))
    );
    assert_eq!(
        parse_send_command("layer:clear").unwrap(),
        SendAction::Layer(None)
    );
    assert_eq!(parse_send_command("clear").unwrap(), SendAction::Clear);

    match parse_send_command("osd:edge_flash:20,255,140:6").unwrap() {
        SendAction::Osd { style, row, rgb, duration_ms, .. } => {
            assert_eq!(style, "edge_flash");
            assert_eq!(row, "edges");
            assert_eq!(rgb, [20, 255, 140]);
            assert_eq!(duration_ms, 600);
        }
        other => panic!("unexpected {other:?}"),
    }

    match parse_send_command("osd:bar:numbers:75:56,189,248").unwrap() {
        SendAction::Osd { style, row, level, rgb, .. } => {
            assert_eq!(style, "bar");
            assert_eq!(row, "numbers");
            assert_eq!(level, 75);
            assert_eq!(rgb, [56, 189, 248]);
        }
        other => panic!("unexpected {other:?}"),
    }

    assert_eq!(
        parse_send_command("alert:255,35,45,15").unwrap(),
        SendAction::Alert { r: 255, g: 35, b: 45, duration_ms: 1500 }
    );
    // Important #1: huge durations must clamp to 25000ms without u32 overflow
    assert_eq!(
        parse_send_command("alert:255,35,45,50000000").unwrap(),
        SendAction::Alert { r: 255, g: 35, b: 45, duration_ms: 25_000 }
    );
    match parse_send_command("osd:edge_flash:20,255,140:50000000").unwrap() {
        SendAction::Osd { duration_ms, .. } => assert_eq!(duration_ms, 25_000),
        other => panic!("unexpected {other:?}"),
    }
    assert!(parse_send_command("bogus:123").is_err());
}

#[test]
fn ipc_client_shared_token_updates_across_clones() {
    let c1 = DaemonIpcClient::new(27182, "old_token_0000000000000000".into());
    let c2 = c1.clone();
    c1.set_token("new_token_1111111111111111".into());
    assert_eq!(c2.current_token(), "new_token_1111111111111111");
}
