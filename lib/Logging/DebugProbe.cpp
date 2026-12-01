// 000-51x-probe: implementation of probePrintf_() for the temporary A/B probe
// macros. Kept in its own TU that does NOT rely on the `Serial` macro: Logging.h
// redefines `Serial` to MySerialImpl::instance (whose symbol is not linked in
// this firmware). `logSerial` is the real HWCDC/HardwareSerial reference and
// is the exact sink every existing LOG_* line already uses, so [PROBE] lines
// land on the same stream the capture script reads.

#include "Logging.h"

#include <cstdarg>
#include <cstdio>

#define PROBE_BUF_LEN 320

void probePrintf_(const char* fmt, ...) {
  char buf[PROBE_BUF_LEN];
  va_list args;
  va_start(args, fmt);
  const int len = vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  if (len <= 0) return;
  // Queue without blocking even when HWCDC reports disconnected (same policy
  // as logPrintf in Logging.cpp).
  logSerial.print(buf);
}
