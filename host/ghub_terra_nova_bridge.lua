-- Terra Nova <-> Logitech G HUB Bridge (Option A — Zero Extra OS Permissions)
-- Paste into Logitech G HUB -> Game Profile (e.g. Counter-Strike 2) -> Scripting.
--
-- 1) Hardware Tactical Switch: Automatically notifies the Terra Nova (wired USB OR 2.4 GHz
--    dongle) when the game profile activates/deactivates via the USB HID ScrollLock LED bit.
--    Because the hardware gate lives in firmware (top-edge physical Game Mode switch), this
--    only affects Game-Mode visuals and NEVER enables SOCD in Standard Mode.
-- 2) Custom G-Key Actions: Use G HUB "Launch Application" macros targeting `terra-nova` with:
--      --send theme:synthwave
--      --send osd:edge_flash:20,255,140:6
--      --send alert:255,35,45,15
--      --send layer:4
--      --send clear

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
