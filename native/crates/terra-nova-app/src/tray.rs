// SPDX-License-Identifier: GPL-2.0-or-later
//! Native OS Menu Bar (macOS) / System Tray (Windows & Linux) controller.

use tray_icon::menu::{Menu, MenuEvent, MenuId, MenuItem, PredefinedMenuItem};
use tray_icon::{Icon, TrayIcon, TrayIconBuilder};

use crate::theme::make_icon_rgba;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TrayAction {
    OpenUi,
    ThemeSunset,
    ThemeNight,
    ThemeDawn,
    ThemeCustom,
    ToggleAudio,
    Quit,
}

pub struct TrayController {
    tray: TrayIcon,
    status_item: MenuItem,
    id_open: MenuId,
    id_sunset: MenuId,
    id_night: MenuId,
    id_dawn: MenuId,
    id_custom: MenuId,
    id_audio: MenuId,
    id_quit: MenuId,
    last_dormant: bool,
}

impl TrayController {
    pub fn try_new() -> Option<Self> {
        let icon = Icon::from_rgba(make_icon_rgba(32, true), 32, 32).ok()?;
        let menu = Menu::new();
        let status_item = MenuItem::new("Terra Nova — Dormant (No Keyboard)", false, None);
        let open_item = MenuItem::new("Open Control Center", true, None);
        let sunset_item = MenuItem::new("Seascape: Sunset", true, None);
        let night_item = MenuItem::new("Seascape: Moonlit Night", true, None);
        let dawn_item = MenuItem::new("Seascape: Sakura Dawn", true, None);
        let custom_item = MenuItem::new("Seascape: Custom Slot", true, None);
        let audio_item = MenuItem::new("Toggle Audio-Reactive Seascape", true, None);
        let quit_item = MenuItem::new("Quit Terra Nova", true, None);

        let _ = menu.append(&status_item);
        let _ = menu.append(&PredefinedMenuItem::separator());
        let _ = menu.append(&open_item);
        let _ = menu.append(&PredefinedMenuItem::separator());
        let _ = menu.append(&sunset_item);
        let _ = menu.append(&night_item);
        let _ = menu.append(&dawn_item);
        let _ = menu.append(&custom_item);
        let _ = menu.append(&PredefinedMenuItem::separator());
        let _ = menu.append(&audio_item);
        let _ = menu.append(&PredefinedMenuItem::separator());
        let _ = menu.append(&quit_item);

        let tray = TrayIconBuilder::new()
            .with_menu(Box::new(menu))
            .with_tooltip("Terra Nova — Dormant (No Keyboard)")
            .with_icon(icon)
            .build()
            .ok()?;

        Some(Self {
            tray,
            status_item,
            id_open: open_item.id().clone(),
            id_sunset: sunset_item.id().clone(),
            id_night: night_item.id().clone(),
            id_dawn: dawn_item.id().clone(),
            id_custom: custom_item.id().clone(),
            id_audio: audio_item.id().clone(),
            id_quit: quit_item.id().clone(),
            last_dormant: true,
        })
    }

    pub fn update_status(&mut self, text: &str, dormant: bool) {
        self.status_item.set_text(text);
        let _ = self.tray.set_tooltip(Some(text));
        if dormant != self.last_dormant {
            if let Ok(ic) = Icon::from_rgba(make_icon_rgba(32, dormant), 32, 32) {
                let _ = self.tray.set_icon(Some(ic));
            }
            self.last_dormant = dormant;
        }
    }

    pub fn poll_action(&self) -> Option<TrayAction> {
        let ev = MenuEvent::receiver().try_recv().ok()?;
        if ev.id == self.id_open {
            Some(TrayAction::OpenUi)
        } else if ev.id == self.id_sunset {
            Some(TrayAction::ThemeSunset)
        } else if ev.id == self.id_night {
            Some(TrayAction::ThemeNight)
        } else if ev.id == self.id_dawn {
            Some(TrayAction::ThemeDawn)
        } else if ev.id == self.id_custom {
            Some(TrayAction::ThemeCustom)
        } else if ev.id == self.id_audio {
            Some(TrayAction::ToggleAudio)
        } else if ev.id == self.id_quit {
            Some(TrayAction::Quit)
        } else {
            None
        }
    }
}
