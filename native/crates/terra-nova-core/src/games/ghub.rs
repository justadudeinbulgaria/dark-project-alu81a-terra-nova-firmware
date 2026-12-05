// SPDX-License-Identifier: GPL-2.0-or-later
//! Logitech G HUB integration (Option A — zero extra OS permissions):
//! - Hardware ScrollLock Lua script for zero-daemon CS2 Game-Mode tactical trigger
//! - Ready-made G HUB "Launch Application" macro actions invoking `terra-nova --send ...`

pub fn ghub_lua_script() -> &'static str {
    r#"-- Terra Nova <-> Logitech G HUB Bridge (Option A — Zero Extra OS Permissions)
-- Paste into Logitech G HUB -> Game Profile (e.g. Counter-Strike 2) -> Scripting.
--
-- 1) Hardware Tactical Switch: Automatically notifies the Terra Nova (wired USB OR 2.4 GHz
--    dongle) when the game profile activates/deactivates via the USB HID ScrollLock LED bit.
--    Because the hardware gate lives in firmware (top-edge physical Game Mode switch), this
--    only changes Game-Mode lighting and NEVER enables SOCD in Standard Mode.
-- 2) For custom G-key triggers (switching Seascape themes, triggering OSD flashes, or
--    switching _USER0.._USER5 layers), bind a G HUB "Launch Application" macro pointing to
--    `terra-nova` with arguments like `--send theme:synthwave` (see App -> API & Integrations).

function OnEvent(event, arg)
    if event == "PROFILE_ACTIVATED" then
        if not IsKeyLockOn("scrolllock") then
            PressAndReleaseKey("scrolllock")
        end
    elseif event == "PROFILE_DEACTIVATED" then
        if IsKeyLockOn("scrolllock") then
            PressAndReleaseKey("scrolllock")
        end
    end
end
"#
}

pub fn ghub_macro_recipes(exe_path: &str) -> Vec<(String, String)> {
    vec![
        (
            "Switch Seascape -> Sunset".into(),
            format!("\"{exe_path}\" --send theme:sunset"),
        ),
        (
            "Switch Seascape -> Moonlit Night".into(),
            format!("\"{exe_path}\" --send theme:night"),
        ),
        (
            "Switch Seascape -> Custom Slot".into(),
            format!("\"{exe_path}\" --send theme:custom"),
        ),
        (
            "Emerald Kill / Ready Edge Flash".into(),
            format!("\"{exe_path}\" --send osd:edge_flash:20,255,140:6"),
        ),
        (
            "Crimson Warning Top-Row Alert (1.5s)".into(),
            format!("\"{exe_path}\" --send alert:255,35,45,15"),
        ),
        (
            "Switch App Profile Layer -> _USER0 (L4)".into(),
            format!("\"{exe_path}\" --send layer:4"),
        ),
        (
            "Clear App Layer / Visuals".into(),
            format!("\"{exe_path}\" --send clear"),
        ),
    ]
}
