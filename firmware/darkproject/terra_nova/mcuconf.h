// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include_next <mcuconf.h>

/* Verified 96 MHz PLL clock matching stock Terra Nova (12 MHz HSE / 2 * 16 = 96 MHz, USB / 2 = 48 MHz) */
#undef WB32_PLLMUL_VALUE
#define WB32_PLLMUL_VALUE 16

#undef WB32_USBPRE
#define WB32_USBPRE WB32_USBPRE_DIV2

/* Verified peripherals from stock disassembly: UART3 (wireless), QSPI (external SPI flash), SPIM2 (WS2812) */
#undef WB32_SERIAL_USE_UART3
#define WB32_SERIAL_USE_UART3 TRUE

#undef WB32_SPI_USE_QSPI
#define WB32_SPI_USE_QSPI TRUE

#undef WB32_SPI_USE_SPIM2
#define WB32_SPI_USE_SPIM2 TRUE
