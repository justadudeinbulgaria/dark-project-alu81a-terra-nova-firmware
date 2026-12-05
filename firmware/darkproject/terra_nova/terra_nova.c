// SPDX-License-Identifier: GPL-2.0-or-later

#include "terra_nova.h"
#include "usb_main.h"

const uint8_t tn_bat_bar_leds[10] = {65, 64, 63, 62, 61, 60, 59, 58, 57, 56};

#ifdef RGB_MATRIX_ENABLE
/* Verified verbatim from stock Terra Nova V0020 @ 0x080107CD (81 LEDs) */
led_config_t g_led_config = {
    {
        /* Row 0: Esc, F1-F12, Del */
        {67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, NO_LED},
        /* Row 1: ~, 1-0, -, =, Backspace, Home */
        {66, 65, 64, 63, 62, 61, 60, 59, 58, 57, 56, 55, 54, 53, 52},
        /* Row 2: Tab, Q-\, End */
        {37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51},
        /* Row 3: Caps, A-', Enter, PgUp */
        {36, 35, 34, 33, 32, 31, 30, 29, 28, 27, 26, 25, 24, 23, NO_LED},
        /* Row 4: LShift, Z-/, RShift, Up, PgDn */
        {4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 20, 21, 22, NO_LED},
        /* Row 5: LCtrl, LGUI, LAlt, Space, RAlt, Fn, Left, Down, Right */
        {3, 2, 1, 0, NO_LED, NO_LED, NO_LED, NO_LED, NO_LED, NO_LED, 15, 16, 17, 18, 19},
    },
    {
        {37, 50}, {25, 50}, {12, 50}, {0, 50}, {0, 40}, {22, 40}, {32, 40}, {42, 40}, {52, 40}, {62, 40},
        {72, 40}, {82, 40}, {92, 40}, {102, 40}, {112, 40}, {100, 50}, {110, 50}, {130, 50}, {140, 50}, {150, 50},
        {122, 40}, {140, 40}, {150, 40}, {150, 30}, {127, 30}, {117, 30}, {107, 30}, {97, 30}, {87, 30}, {77, 30},
        {67, 30}, {57, 30}, {47, 30}, {37, 30}, {27, 30}, {17, 30}, {0, 30}, {0, 20}, {15, 20}, {25, 20},
        {35, 20}, {45, 20}, {55, 20}, {65, 20}, {75, 20}, {85, 20}, {95, 20}, {105, 20}, {115, 20}, {125, 20},
        {140, 20}, {150, 20}, {150, 10}, {140, 10}, {120, 10}, {110, 10}, {100, 10}, {90, 10}, {80, 10}, {70, 10},
        {60, 10}, {50, 10}, {40, 10}, {30, 10}, {20, 10}, {10, 10}, {0, 10}, {0, 0}, {15, 0}, {25, 0},
        {35, 0}, {45, 0}, {60, 0}, {70, 0}, {80, 0}, {90, 0}, {105, 0}, {115, 0}, {125, 0}, {135, 0},
        {150, 0},
    },
    {
        4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
        4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
        4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
        4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
        4,
    },
};
#endif

static uint8_t  last_bt_channel    = DEVS_BT1;
static uint32_t wls_startup_timer  = 0;
static uint32_t mode_poll_timer    = 0;
static uint8_t  last_mode_raw      = 0xFF;
static uint32_t usb_unplug_counter = 0;

tn_mode_switch_t terra_nova_read_mode_switch(void) {
    /* C14 & C15 are configured InputHigh once at init & wakeup; no blocking delay on every poll */
    bool bt_high  = readPin(C15);
    bool g24_high = readPin(C14);
    if (!bt_high && g24_high) {
        return TN_MODE_BT;
    }
    if (bt_high && !g24_high) {
        return TN_MODE_2G4;
    }
    return TN_MODE_USB;
}

bool terra_nova_read_os_switch_mac_detent(void) {
    return !readPin(C9);
}

bool terra_nova_is_usb_powered(void) {
    return readPin(B9);
}

bool terra_nova_is_charging(void) {
    return !readPin(C7);
}

uint8_t terra_nova_get_battery_pct(void) {
    return *md_getp_bat();
}

void terra_nova_set_rgb_power(bool on) {
    if (on) {
        writePinHigh(B13);
    } else {
        writePinLow(B13);
    }
}

void terra_nova_set_last_bt_channel(uint8_t bt_dev) {
    if (bt_dev >= DEVS_BT1 && bt_dev <= DEVS_BT5) {
        last_bt_channel = bt_dev;
    }
}

uint8_t terra_nova_get_last_bt_channel(void) {
    return last_bt_channel;
}

/* USB D+ pull-up power control verified from stock @ 0x08003014 / 0x08003024 */
void usb_power_connect(void) {
    writePinLow(C13);
}

void usb_power_disconnect(void) {
    writePinHigh(C13);
}

/* EXTI wakeup hooks verified from stock @ 0x08003034 / 0x08003050 */
void palcallback_cb(uint8_t line) {
    if (line == PAL_PAD(B9)) {
        lpwr_set_sleep_wakeupcd(LPWR_WAKEUP_CABLE);
    } else if (line == PAL_PAD(C14) || line == PAL_PAD(C15)) {
        lpwr_set_sleep_wakeupcd(LPWR_WAKEUP_SWITCH);
    }
}

void lpwr_exti_init_hook(void) {
    setPinInput(B9);
    waitInputPinDelay();
    palEnableLineEvent(B9, PAL_EVENT_MODE_RISING_EDGE);

    setPinInputHigh(C15);
    waitInputPinDelay();
    palEnableLineEvent(C15, PAL_EVENT_MODE_FALLING_EDGE);

    setPinInputHigh(C14);
    waitInputPinDelay();
    palEnableLineEvent(C14, PAL_EVENT_MODE_FALLING_EDGE);
}

void lpwr_presleep_hook(void) {
    writePinLow(B13);
}

static void tn_sync_mode_switch(bool force);

void lpwr_wakeup_hook(void) {
    writePinHigh(B13);
    setPinInputHigh(C14);
    setPinInputHigh(C15);
    waitInputPinDelay();
    tn_sync_mode_switch(true);
}

bool lpwr_is_allow_timeout_hook(void) {
    if (wireless_get_current_devs() == DEVS_USB) {
        return !readPin(B9);
    }
    return true;
}

static void tn_sync_mode_switch(bool force) {
    if (!force && sync_timer_elapsed32(mode_poll_timer) < 50) {
        return;
    }
    mode_poll_timer = sync_timer_read32();

    tn_mode_switch_t mode = terra_nova_read_mode_switch();
    if (!force && (uint8_t)mode == last_mode_raw) {
        return;
    }
    last_mode_raw = (uint8_t)mode;

    uint8_t cur    = wireless_get_current_devs();
    uint8_t target = DEVS_USB;
    switch (mode) {
        case TN_MODE_USB:
            target = DEVS_USB;
            break;
        case TN_MODE_BT:
            target = last_bt_channel;
            break;
        case TN_MODE_2G4:
            target = DEVS_2G4;
            break;
    }
    /* On forced startup/wakeup sync, pass opposite old_devs (matching stock @ 0x08003DAE)
     * so set_transport() runs after protocol_post_init() sets chibios_driver. */
    uint8_t old_devs = force ? ((target == DEVS_USB) ? DEVS_BT1 : DEVS_USB) : cur;
    wireless_devs_change(old_devs, target, false);
}

void keyboard_post_init_kb(void) {
    /* Configure ONLY verified output pins (B13 LED power gate, C13 USB D+ gate) */
    setPinOutput(B13);
    writePinHigh(B13);
    setPinOutput(C13);
    writePinLow(C13);

    /* Configure verified input pins */
    setPinInput(B9);
    setPinInputHigh(C7);
    setPinInputHigh(C9);
    setPinInputHigh(C14);
    setPinInputHigh(C15);
    waitInputPinDelay();

    wireless_init();
    wls_startup_timer = sync_timer_read32();
    if (wls_startup_timer == 0) {
        wls_startup_timer = 1;
    }
    tn_sync_mode_switch(true);

    keyboard_post_init_user();
}

void wireless_post_task(void) {
    if (wls_startup_timer != 0 && sync_timer_elapsed32(wls_startup_timer) >= 100) {
        md_send_devctrl(MD_SND_CMD_DEVCTRL_FW_VERSION);
#ifdef TN_DISABLE_RF_SHORT_SLEEP
        md_send_devctrl(MD_SND_CMD_DEVCTRL_SLEEP_BT_DIS);
        md_send_devctrl(MD_SND_CMD_DEVCTRL_SLEEP_2G4_DIS);
#else
        md_send_devctrl(MD_SND_CMD_DEVCTRL_SLEEP_BT_EN);
        md_send_devctrl(MD_SND_CMD_DEVCTRL_SLEEP_2G4_EN);
#endif
        tn_sync_mode_switch(true);
        wls_startup_timer = 0;
    }

    /* If in USB mode with cable unplugged, disconnect D+ and sleep like stock @ 0x08003DCC */
    if (!readPin(B9) && wireless_get_current_devs() == DEVS_USB) {
        if (++usb_unplug_counter >= 1000) {
            usb_unplug_counter = 0;
            usbStop(&USB_DRIVER);
            usbDisconnectBus(&USB_DRIVER);
            writePinHigh(C13);
            lpwr_set_timeout_manual(true);
        }
    } else {
        usb_unplug_counter = 0;
    }

    tn_sync_mode_switch(false);
}

/* Preserve stock Ctrl+Esc (and Esc) DFU bootmagic without wiping EEPROM unless LShift is also held */
void bootmagic_scan(void) {
    matrix_scan();
    wait_ms(10);
    matrix_scan();

    bool esc_held    = (matrix_get_row(0) & (1 << 0)) != 0;
    bool lshift_held = (matrix_get_row(4) & (1 << 0)) != 0;

    if (esc_held) {
        if (lshift_held) {
            eeconfig_disable();
        }
        bootloader_jump();
    }
}
