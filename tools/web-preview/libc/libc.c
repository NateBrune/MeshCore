// Minimal libc for the WebAssembly build of the map renderer: only what MapView needs. Compiled with -fno-builtin,
// so that the loops below aren't turned into calls of themselves
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>

size_t strlen(const char* s);

#define IMPORT(name) __attribute__((import_module("env"), import_name(name)))
IMPORT("atan2") double js_atan2(double y, double x);
IMPORT("asin") double js_asin(double x);
IMPORT("acos") double js_acos(double x);
IMPORT("atan") double js_atan(double x);
IMPORT("tan") double js_tan(double x);
IMPORT("log10") double js_log10(double x);
IMPORT("fmod") double js_fmod(double x, double y);

// ---- memory

void* memcpy(void* d, const void* s, size_t n) {
  unsigned char* a = d;
  const unsigned char* b = s;
  while (n--) *a++ = *b++;
  return d;
}
void* memmove(void* d, const void* s, size_t n) {
  unsigned char* a = d;
  const unsigned char* b = s;
  if (a < b) { while (n--) *a++ = *b++; }
  else { a += n; b += n; while (n--) *--a = *--b; }
  return d;
}
void* memset(void* d, int c, size_t n) {
  unsigned char* a = d;
  while (n--) *a++ = (unsigned char)c;
  return d;
}
int memcmp(const void* x, const void* y, size_t n) {
  const unsigned char *a = x, *b = y;
  for (; n--; a++, b++) if (*a != *b) return *a - *b;
  return 0;
}
void* memchr(const void* s, int c, size_t n) {
  const unsigned char* a = s;
  for (; n--; a++) if (*a == (unsigned char)c) return (void*)a;
  return 0;
}
size_t strlen(const char* s) { const char* p = s; while (*p) p++; return p - s; }
int strcmp(const char* a, const char* b) {
  while (*a && *a == *b) { a++; b++; }
  return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char* a, const char* b, size_t n) {
  for (; n; n--, a++, b++) {
    if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
  }
  return 0;
}
char* strcpy(char* d, const char* s) { char* r = d; while ((*d++ = *s++)) { } return r; }
char* strncpy(char* d, const char* s, size_t n) {
  size_t i = 0;
  for (; i < n && s[i]; i++) d[i] = s[i];
  for (; i < n; i++) d[i] = 0;
  return d;
}
char* strchr(const char* s, int c) {
  for (;; s++) { if (*s == (char)c) return (char*)s; if (!*s) return 0; }
}
char* strrchr(const char* s, int c) {
  const char* r = 0;
  for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char*)r; }
}
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

// ---- heap: first fit, in address order, neighbours merged when freed

extern unsigned char __heap_base;
typedef struct Block { size_t size; struct Block* next; } Block;   // size includes this header; next: free ones only
static Block* free_list = 0;
static uintptr_t heap_top = 0;

void free(void* p);

void* malloc(size_t n) {
  size_t need = (n + sizeof(Block) + 15) & ~(size_t)15;
  for (Block **at = &free_list, *b; (b = *at); at = &b->next) {
    if (b->size < need) continue;
    if (b->size - need >= 64) {   // split, the rest stays free
      Block* r = (Block*)((char*)b + need);
      r->size = b->size - need;
      r->next = b->next;
      *at = r;
      b->size = need;
    } else {
      *at = b->next;
    }
    return b + 1;
  }
  if (!heap_top) heap_top = ((uintptr_t)&__heap_base + 15) & ~(uintptr_t)15;
  uintptr_t end = heap_top + need, have = (uintptr_t)__builtin_wasm_memory_size(0) * 65536;
  if (end > have && __builtin_wasm_memory_grow(0, (end - have + 65535) / 65536) == (size_t)-1) return 0;
  Block* b = (Block*)heap_top;
  b->size = need;
  heap_top = end;
  return b + 1;
}

void free(void* p) {
  if (!p) return;
  Block* b = (Block*)p - 1;
  Block **at = &free_list, *prev = 0;
  while (*at && *at < b) { prev = *at; at = &(*at)->next; }
  b->next = *at;
  *at = b;
  if (b->next && (char*)b + b->size == (char*)b->next) { b->size += b->next->size; b->next = b->next->next; }
  if (prev && (char*)prev + prev->size == (char*)b) { prev->size += b->size; prev->next = b->next; }
}

// ---- math that isn't in mathf.c

float sqrtf(float x) { return __builtin_sqrtf(x); }
float fabsf(float x) { return __builtin_fabsf(x); }
float floorf(float x) { return __builtin_floorf(x); }
float ceilf(float x) { return __builtin_ceilf(x); }
float truncf(float x) { return __builtin_truncf(x); }
double sqrt(double x) { return __builtin_sqrt(x); }
double fabs(double x) { return __builtin_fabs(x); }
double floor(double x) { return __builtin_floor(x); }
double ceil(double x) { return __builtin_ceil(x); }
// as x86-64 glibc (minss/maxss): the second one when they're equal, the other one when one is NaN
float fminf(float x, float y) { if (x != x) return y; if (y != y) return x; return x < y ? x : y; }
float fmaxf(float x, float y) { if (x != x) return y; if (y != y) return x; return x > y ? x : y; }
float roundf(float x) {
  float t = __builtin_truncf(x);
  if (__builtin_fabsf(x - t) >= 0.5f) t += x > 0 ? 1 : -1;
  return t;
}
// long is 32 bits here and 64 on a PC: wraps around the same way for anything that fits in 64 bits
long lroundf(float x) { return (long)(long long)roundf(x); }
float hypotf(float x, float y) { double a = x, b = y; return (float)__builtin_sqrt(a * a + b * b); }
float atan2f(float y, float x) { return (float)js_atan2(y, x); }
float asinf(float x) { return (float)js_asin(x); }
float acosf(float x) { return (float)js_acos(x); }
float atanf(float x) { return (float)js_atan(x); }
float tanf(float x) { return (float)js_tan(x); }
float log10f(float x) { return (float)js_log10(x); }
float fmodf(float x, float y) { return (float)js_fmod(x, y); }
// x - n * y with n the closest integer (the even one at a tie). Exact, as fmod is
float remainderf(float x, float y) {
  double ay = __builtin_fabs((double)y), r = js_fmod(x, ay);
  if (r != r || ay == 0) return __builtin_nanf("");
  long long n = (long long)__builtin_fabs(((double)x - r) / ay);   // an integer, as both are exact
  double ar = __builtin_fabs(r);
  if (2 * ar > ay || (2 * ar == ay && (n & 1))) r += r > 0 ? -ay : ay;
  return (float)r;
}

// ---- snprintf: %d %i %u %x %X %c %s %f %%, with flags '-' '0', width, precision and 'l'.
// %f rounds the exact binary value, as glibc does

typedef struct { char* s; size_t n, len; } Out;
static void put(Out* o, char c) { if (o->len + 1 < o->n) o->s[o->len] = c; o->len++; }
static void pad(Out* o, int k, char c) { while (k-- > 0) put(o, c); }

static void field(Out* o, const char* body, int len, const char* sign, int width, int left, int zero) {
  int sl = sign ? (int)strlen(sign) : 0, padn = width - len - sl;
  if (!left && !zero) pad(o, padn, ' ');
  for (int i = 0; i < sl; i++) put(o, sign[i]);
  if (!left && zero) pad(o, padn, '0');
  for (int i = 0; i < len; i++) put(o, body[i]);
  if (left) pad(o, padn, ' ');
}

static int utoa(char* buf, unsigned long long v, int base, int upper) {
  char t[24];
  int n = 0;
  do { int d = (int)(v % base); t[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); v /= base; } while (v);
  for (int i = 0; i < n; i++) buf[i] = t[n - 1 - i];
  return n;
}

// |v| rounded to 'prec' decimals, half to even on the exact value. Exact while |v| * 10^prec < 2^60 or so
static int ftoa(char* buf, double v, int prec) {
  union { double d; uint64_t i; } u = { v };
  uint64_t m = u.i & 0xFFFFFFFFFFFFFull;
  int e = (int)(u.i >> 52 & 0x7FF);
  if (e == 0x7FF) { buf[0] = m ? 'n' : 'i'; buf[1] = m ? 'a' : 'n'; buf[2] = m ? 'n' : 'f'; return 3; }
  if (e) m |= 1ull << 52; else e = 1;
  e -= 1075;   // v = m * 2^e
  uint64_t p10 = 1;
  for (int i = 0; i < prec; i++) p10 *= 10;
  uint64_t q;
  if (prec > 3 || e >= 0) {   // not exact, and not used
    double a = v < 0 ? -v : v;
    q = (uint64_t)(a * (double)p10 + 0.5);
  } else {
    uint64_t x = m * p10;   // < 2^63 for prec <= 3
    int s = -e;
    if (s > 63) q = 0;      // below half of the last decimal
    else {
      uint64_t whole = x >> s, rest = x - (whole << s), half = 1ull << (s - 1);
      q = whole;
      if (rest > half || (rest == half && (q & 1))) q++;
    }
  }
  char t[32];
  int n = utoa(t, q, 10, 0);
  int len = 0;
  if (n <= prec) {   // 0.00x
    buf[len++] = '0';
    if (prec) buf[len++] = '.';
    for (int i = 0; i < prec - n; i++) buf[len++] = '0';
    for (int i = 0; i < n; i++) buf[len++] = t[i];
  } else {
    for (int i = 0; i < n - prec; i++) buf[len++] = t[i];
    if (prec) buf[len++] = '.';
    for (int i = n - prec; i < n; i++) buf[len++] = t[i];
  }
  return len;
}

int vsnprintf(char* s, size_t n, const char* fmt, va_list ap) {
  Out o = { s, n, 0 };
  for (; *fmt; fmt++) {
    if (*fmt != '%') { put(&o, *fmt); continue; }
    fmt++;
    int left = 0, zero = 0, width = 0, prec = -1, lng = 0;
    for (;; fmt++) {
      if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else break;
    }
    if (*fmt == '*') { width = va_arg(ap, int); fmt++; }
    while (*fmt >= '0' && *fmt <= '9') width = width * 10 + *fmt++ - '0';
    if (*fmt == '.') {
      fmt++;
      prec = 0;
      if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
      while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + *fmt++ - '0';
    }
    while (*fmt == 'l') { lng++; fmt++; }
    char buf[64];
    int len;
    switch (*fmt) {
      case 'd': case 'i': {
        long long v = lng > 1 ? va_arg(ap, long long) : lng ? va_arg(ap, long) : va_arg(ap, int);
        len = utoa(buf, v < 0 ? -(unsigned long long)v : (unsigned long long)v, 10, 0);
        field(&o, buf, len, v < 0 ? "-" : 0, width, left, zero && prec < 0);
        break;
      }
      case 'u': case 'x': case 'X': {
        unsigned long long v = lng > 1 ? va_arg(ap, unsigned long long) : lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
        len = utoa(buf, v, *fmt == 'u' ? 10 : 16, *fmt == 'X');
        field(&o, buf, len, 0, width, left, zero && prec < 0);
        break;
      }
      case 'c': buf[0] = (char)va_arg(ap, int); field(&o, buf, 1, 0, width, left, 0); break;
      case 's': {
        const char* v = va_arg(ap, const char*);
        if (!v) v = "(null)";
        int l = 0;
        while (v[l] && (prec < 0 || l < prec)) l++;
        field(&o, v, l, 0, width, left, 0);
        break;
      }
      case 'f': {
        double v = va_arg(ap, double);
        len = ftoa(buf, v, prec < 0 ? 6 : prec);
        int neg = (v < 0 || (v == 0 && 1 / v < 0));
        field(&o, buf, len, neg ? "-" : 0, width, left, zero);
        break;
      }
      case '%': put(&o, '%'); break;
      default: put(&o, '%'); if (*fmt) put(&o, *fmt); else fmt--; break;
    }
  }
  if (n) s[o.len < n ? o.len : n - 1] = 0;
  return (int)o.len;
}

int snprintf(char* s, size_t n, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(s, n, fmt, ap);
  va_end(ap);
  return r;
}
