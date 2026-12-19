#include "log.h"
#include <stdarg.h>

void logf_P(const char* fmt, ...) {
  char line[112];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf_P(line, sizeof line, fmt, ap);
  va_end(ap);
  Serial.print('[');
  Serial.print(millis());
  Serial.print(F("] "));
  Serial.println(line);
}
