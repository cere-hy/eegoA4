#pragma once

// 000-51x-probe: temporary instrumentation only. Two macros, seven probe
// groups (A1-A5 / B6-B8) across the open-book and power paths. This header
// lives in lib/Logging/include so every TU can reach it with
// #include <DebugProbe.h> (that directory is already on the global include
// path — Logging.h is included the same way everywhere).
//
// Output goes through probePrintf_() (implemented in DebugProbe.cpp) rather
// than Serial.printf directly: Logging.h redefines the `Serial` macro to
// MySerialImpl::instance in every TU that includes it, and that symbol is not
// linked in this firmware. The helper lives in a TU that does NOT include
// Logging.h, so it writes to the real Arduino serial. It also keeps the
// literal "[PROBE]" tag the capture filter needs (ESP_LOGI renders "I (t)
// PROBE:" with no brackets and would match nothing).

#include <Arduino.h>

// Implemented in lib/Logging/src/DebugProbe.cpp.
void probePrintf_(const char* fmt, ...);

#ifndef PROBE_TAG
#define PROBE_TAG "PROBE"
#endif

// Arduino framework (not bare ESP-IDF): millis() is always available. The
// esp_log_timestamp() fallback from the code order is only for IDF-only builds
// and is kept here as a switchable alternative.
#ifndef PROBE_NOW
#define PROBE_NOW() millis()
#endif

// Plain probe: timestamp | payload.
#define PROBE(fmt, ...)                                                       \
  probePrintf_("[PROBE] %7lu | " fmt "\n", (unsigned long)PROBE_NOW(),         \
               ##__VA_ARGS__)

// Return-chain probe: timestamp + three nested return addresses + payload.
// ra0 = immediate caller, ra1 = one frame up, ra2 = one frame further up.
// Decode with:  <toolchain>-addr2line -e firmware.elf -f -C <ra0> <ra1> <ra2>
// On ESP32-C3 flash is XIP (no load offset), so the logged addresses feed
// addr2line directly.
#define PROBE_RA(fmt, ...)                                                    \
  probePrintf_("[PROBE] %7lu | ra0=0x%08x ra1=0x%08x ra2=0x%08x | " fmt "\n", \
               (unsigned long)PROBE_NOW(),                                    \
               (unsigned)__builtin_return_address(0),                         \
               (unsigned)__builtin_return_address(1),                         \
               (unsigned)__builtin_return_address(2),                         \
               ##__VA_ARGS__)
