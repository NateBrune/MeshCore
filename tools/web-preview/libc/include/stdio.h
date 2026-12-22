// Minimal libc for the WebAssembly build of the map renderer: only what MapView needs
#pragma once
#include <stddef.h>
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif
int snprintf(char* s, size_t n, const char* fmt, ...);
int vsnprintf(char* s, size_t n, const char* fmt, va_list ap);
#ifdef __cplusplus
}
#endif
