-- Paste into Logitech G HUB -> Counter-Strike 2 Profile -> Scripting.
-- Automatically notifies the Terra Nova (wired USB OR 2.4 GHz dongle) when CS2 gains
-- or loses focus via the USB HID ScrollLock LED bit.
-- Because the hardware gate lives in firmware (C9 physical Game Mode switch), this does
-- nothing to visuals unless the top-edge switch is in the Mac / Game Mode detent.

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
