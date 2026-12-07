#pragma once

// 34-remoteproto: remote-control lightweight boot mode.
//
// Entered exactly like WiFi-transfer mode: one-shot boot_mode=REMOTE is armed
// then esp_restart() is called. At boot the flag is consumed (destructive read)
// BEFORE any BLE/font setup. Unlike WiFi mode, REMOTE must keep the FULL BLE
// stack alive — it must NOT enter the WIFI_TRANSFER_ACTIVE() skip gate — so
// this latch is deliberately separate from wifitransfer::active().
namespace remoteboot {

// Set once in setup() after bootmode::consume() returns REMOTE AND the reset
// was a software restart. Also locks the front-button remap back to factory
// defaults (34-remoteproto R3 fix).
void activate();

// Runtime latch (true only for the lifetime of a remote-control boot).
bool active();

// R3 fix: pin SETTINGS.frontButton* to the factory defaults so every key —
// touch grid, side Up/Down, under-screen Left/Back/Right, long-press exit —
// goes through the SAME logical-button interface with a known physical bit.
// Must be called AFTER SETTINGS.loadFromFile().
void lockFactoryButtonMap();

// Compile-time portion (always enabled for the remote build).
constexpr bool compiledEnabled() { return true; }

}  // namespace remoteboot

// Remote mode must be checked as its own latch, independent of WiFi mode.
#define REMOTE_BOOT_ACTIVE() (::remoteboot::compiledEnabled() && ::remoteboot::active())
