// Single precision math for the WebAssembly build of the map renderer.
//
// sinf, cosf, expf, logf and powf follow the algorithms and tables of Arm's optimized-routines (MIT licence), which
// is what glibc uses too, so that the frames come out the same as those of the native preview tool, bit for bit
// (check.sh compares them). The rest is computed in double precision and rounded, which gives the same results as
// glibc for these functions.
#include <stdint.h>

typedef union { float f; uint32_t i; } F32;
typedef union { double d; uint64_t i; } F64;
static inline uint32_t asuint(float f) { F32 u; u.f = f; return u.i; }
static inline float asfloat(uint32_t i) { F32 u; u.i = i; return u.f; }
static inline uint64_t asuint64(double d) { F64 u; u.d = d; return u.i; }
static inline double asdouble(uint64_t i) { F64 u; u.i = i; return u.d; }

#define NANF (__builtin_nanf(""))
#define INFF (__builtin_inff())

// ---- sinf, cosf

typedef struct {
  double sign[4];
  double hpi_inv, hpi;
  double c0, c1, c2, c3, c4;
  double s1, s2, s3;
} sincos_t;

static const sincos_t sincosf_table[2] = {
  { { 1.0, -1.0, -1.0, 1.0 }, 0x1.45F306DC9C883p+23, 0x1.921FB54442D18p0,
    0x1p0, -0x1.ffffffd0c621cp-2, 0x1.55553e1068f19p-5, -0x1.6c087e89a359dp-10, 0x1.99343027bf8c3p-16,
    -0x1.555545995a603p-3, 0x1.1107605230bc4p-7, -0x1.994eb3774cf24p-13 },
  { { 1.0, -1.0, -1.0, 1.0 }, 0x1.45F306DC9C883p+23, 0x1.921FB54442D18p0,
    -0x1p0, 0x1.ffffffd0c621cp-2, -0x1.55553e1068f19p-5, 0x1.6c087e89a359dp-10, -0x1.99343027bf8c3p-16,
    -0x1.555545995a603p-3, 0x1.1107605230bc4p-7, -0x1.994eb3774cf24p-13 },
};

static const uint32_t inv_pio4[24] = {
  0x000000a2, 0x0000a2f9, 0x00a2f983, 0xa2f9836e, 0xf9836e4e, 0x836e4e44, 0x6e4e4415, 0x4e441529,
  0x441529fc, 0x1529fc27, 0x29fc2757, 0xfc2757d1, 0x2757d1f5, 0x57d1f534, 0xd1f534dd, 0xf534ddc0,
  0x34ddc0db, 0xddc0db62, 0xc0db6295, 0xdb629599, 0x6295993c, 0x95993c43, 0x993c4390, 0x3c439041,
};

static const double pi63 = 0x1.921FB54442D18p-62, pio4 = 0x1.921FB54442D18p-1;

static inline uint32_t abstop12(float x) { return (asuint(x) >> 20) & 0x7ff; }

static inline float sinf_poly(double x, double x2, const sincos_t* p, int n) {
  if ((n & 1) == 0) {
    double x3 = x * x2, s1 = p->s2 + x2 * p->s3, x7 = x3 * x2, s = x + x3 * p->s1;
    return (float)(s + x7 * s1);
  }
  double x4 = x2 * x2, c2 = p->c3 + x2 * p->c4, c1 = p->c0 + x2 * p->c1, x6 = x4 * x2, c = c1 + x4 * p->c2;
  return (float)(c + x6 * c2);
}

// glibc computes x - n * hpi with a fused multiply-add on x86-64 (its FMA variant). Same result: hpi in two halves
// whose products with n are exact, and x - n * hpi_hi is exact as the two are close
static const double hpi_hi = 0x1.921FB54p0, hpi_lo = 0x1.921FB54442D18p0 - 0x1.921FB54p0;
static inline double reduce_fast(double x, const sincos_t* p, int* np) {
  double r = x * p->hpi_inv;
  int n = ((int32_t)r + 0x800000) >> 24;
  *np = n;
  (void)p;
  return (x - n * hpi_hi) - n * hpi_lo;
}

static inline double reduce_large(uint32_t xi, int* np) {
  const uint32_t* arr = &inv_pio4[(xi >> 26) & 15];
  int shift = (xi >> 23) & 7;
  uint64_t n, res0, res1, res2;
  xi = (xi & 0xffffff) | 0x800000;
  xi <<= shift;
  res0 = xi * arr[0];
  res1 = (uint64_t)xi * arr[4];
  res2 = (uint64_t)xi * arr[8];
  res0 = (res2 >> 32) | (res0 << 32);
  res0 += res1;
  n = (res0 + (1ULL << 61)) >> 62;
  res0 -= n << 62;
  double x = (double)(int64_t)res0;
  *np = (int)n;
  return x * pi63;
}

float sinf(float y) {
  double x = y, s;
  int n;
  const sincos_t* p = &sincosf_table[0];
  if (abstop12(y) < abstop12((float)pio4)) {
    s = x * x;
    if (abstop12(y) < abstop12(0x1p-12f)) return y;
    return sinf_poly(x, s, p, 0);
  } else if (abstop12(y) < abstop12(120.0f)) {
    x = reduce_fast(x, p, &n);
    s = p->sign[n & 3];
    if (n & 2) p = &sincosf_table[1];
    return sinf_poly(x * s, x * x, p, n);
  } else if (abstop12(y) < abstop12(INFF)) {
    uint32_t xi = asuint(y);
    int sign = xi >> 31;
    x = reduce_large(xi, &n);
    s = p->sign[(n + sign) & 3];
    if ((n + sign) & 2) p = &sincosf_table[1];
    return sinf_poly(x * s, x * x, p, n);
  }
  return NANF;
}

float cosf(float y) {
  double x = y, s;
  int n;
  const sincos_t* p = &sincosf_table[0];
  if (abstop12(y) < abstop12((float)pio4)) {
    double x2 = x * x;
    if (abstop12(y) < abstop12(0x1p-12f)) return 1.0f;
    return sinf_poly(x, x2, p, 1);
  } else if (abstop12(y) < abstop12(120.0f)) {
    x = reduce_fast(x, p, &n);
    s = p->sign[n & 3];
    if (n & 2) p = &sincosf_table[1];
    return sinf_poly(x * s, x * x, p, n ^ 1);
  } else if (abstop12(y) < abstop12(INFF)) {
    uint32_t xi = asuint(y);
    int sign = xi >> 31;
    x = reduce_large(xi, &n);
    s = p->sign[(n + sign) & 3];
    if ((n + sign) & 2) p = &sincosf_table[1];
    return sinf_poly(x * s, x * x, p, n ^ 1);
  }
  return NANF;
}

// ---- expf, and exp2 for powf

static const uint64_t exp2f_tab[32] = {
  0x3ff0000000000000, 0x3fefd9b0d3158574, 0x3fefb5586cf9890f, 0x3fef9301d0125b51, 0x3fef72b83c7d517b, 0x3fef54873168b9aa,
  0x3fef387a6e756238, 0x3fef1e9df51fdee1, 0x3fef06fe0a31b715, 0x3feef1a7373aa9cb, 0x3feedea64c123422, 0x3feece086061892d,
  0x3feebfdad5362a27, 0x3feeb42b569d4f82, 0x3feeab07dd485429, 0x3feea47eb03a5585, 0x3feea09e667f3bcd, 0x3fee9f75e8ec5f74,
  0x3feea11473eb0187, 0x3feea589994cce13, 0x3feeace5422aa0db, 0x3feeb737b0cdc5e5, 0x3feec49182a3f090, 0x3feed503b23e255d,
  0x3feee89f995ad3ad, 0x3feeff76f2fb5e47, 0x3fef199bdd85529c, 0x3fef3720dcef9069, 0x3fef5818dcfba487, 0x3fef7c97337b9b5f,
  0x3fefa4afa2a490da, 0x3fefd0765b6e4540,
};
static const double exp2f_poly[3] = { 0x1.c6af84b912394p-5, 0x1.ebfce50fac4f3p-3, 0x1.62e42ff0c52d6p-1 };
static const double exp2f_poly_scaled[3] = { 0x1.c6af84b912394p-5 / 32 / 32 / 32, 0x1.ebfce50fac4f3p-3 / 32 / 32, 0x1.62e42ff0c52d6p-1 / 32 };
static const double exp2f_shift_scaled = 0x1.8p+52 / 32, exp2f_shift = 0x1.8p+52, invln2_scaled = 0x1.71547652b82fep+0 * 32;

static inline uint32_t top12(float x) { return asuint(x) >> 20; }

float expf(float x) {
  uint32_t abstop = top12(x) & 0x7ff;
  if (abstop >= top12(88.0f)) {
    if (asuint(x) == asuint(-INFF)) return 0.0f;
    if (abstop >= top12(INFF)) return x + x;
    if (x > 0x1.62e42ep6f) return INFF;
    if (x < -0x1.9fe368p6f) return 0.0f;
  }
  double xd = x, z = invln2_scaled * xd;
  double kd = z + exp2f_shift;
  uint64_t ki = asuint64(kd);
  kd -= exp2f_shift;
  double r = z - kd;
  uint64_t t = exp2f_tab[ki % 32];
  t += ki << (52 - 5);
  double s = asdouble(t);
  const double* C = exp2f_poly_scaled;
  z = C[0] * r + C[1];
  double r2 = r * r, y = C[2] * r + 1;
  y = z * r2 + y;
  y = y * s;
  return (float)y;
}

static inline float exp2_inline(double xd, uint32_t sign_bias) {
  double kd = xd + exp2f_shift_scaled;
  uint64_t ki = asuint64(kd);
  kd -= exp2f_shift_scaled;
  double r = xd - kd;
  uint64_t t = exp2f_tab[ki % 32];
  uint64_t ski = ki + sign_bias;
  t += ski << (52 - 5);
  double s = asdouble(t);
  const double* C = exp2f_poly;
  double z = C[0] * r + C[1], r2 = r * r, y = C[2] * r + 1;
  y = z * r2 + y;
  y = y * s;
  return (float)y;
}

// ---- logf

static const double logf_tab[16][2] = {
  { 0x1.661ec79f8f3bep+0, -0x1.57bf7808caadep-2 }, { 0x1.571ed4aaf883dp+0, -0x1.2bef0a7c06ddbp-2 },
  { 0x1.49539f0f010b0p+0, -0x1.01eae7f513a67p-2 }, { 0x1.3c995b0b80385p+0, -0x1.b31d8a68224e9p-3 },
  { 0x1.30d190c8864a5p+0, -0x1.6574f0ac07758p-3 }, { 0x1.25e227b0b8ea0p+0, -0x1.1aa2bc79c8100p-3 },
  { 0x1.1bb4a4a1a343fp+0, -0x1.a4e76ce8c0e5ep-4 }, { 0x1.12358f08ae5bap+0, -0x1.1973c5a611cccp-4 },
  { 0x1.0953f419900a7p+0, -0x1.252f438e10c1ep-5 }, { 0x1.0000000000000p+0, 0x0.0p+0 },
  { 0x1.e608cfd9a47acp-1, 0x1.aa5aa5df25984p-5 }, { 0x1.ca4b31f026aa0p-1, 0x1.c5e53aa362eb4p-4 },
  { 0x1.b2036576afce6p-1, 0x1.526e57720db08p-3 }, { 0x1.9c2d163a1aa2dp-1, 0x1.bc2860d224770p-3 },
  { 0x1.886e6037841edp-1, 0x1.1058bc8a07ee1p-2 }, { 0x1.767dcf5534862p-1, 0x1.4043057b6ee09p-2 },
};
static const double logf_ln2 = 0x1.62e42fefa39efp-1;
static const double logf_poly[3] = { -0x1.00ea348b88334p-2, 0x1.5575b0be00b6ap-2, -0x1.ffffef20a4123p-2 };
#define LOG_OFF 0x3f330000

float logf(float x) {
  uint32_t ix = asuint(x);
  if (ix - 0x00800000 >= 0x7f800000 - 0x00800000) {
    if (ix * 2 == 0) return -INFF;
    if (ix == 0x7f800000) return x;
    if ((ix & 0x80000000) || ix * 2 >= 0xff000000) return NANF;
    ix = asuint(x * 0x1p23f);
    ix -= 23 << 23;
  }
  uint32_t tmp = ix - LOG_OFF;
  int i = (tmp >> (23 - 4)) % 16;
  int k = (int32_t)tmp >> 23;
  uint32_t iz = ix - (tmp & 0x1ffu << 23);
  double invc = logf_tab[i][0], logc = logf_tab[i][1], z = (double)asfloat(iz);
  double r = z * invc - 1, y0 = logc + (double)k * logf_ln2;
  const double* A = logf_poly;
  double r2 = r * r, y = A[1] * r + A[2];
  y = A[0] * r2 + y;
  y = y * r2 + (y0 + r);
  return (float)y;
}

// ---- powf

static const double powf_tab[16][2] = {
  { 0x1.661ec79f8f3bep+0, -0x1.efec65b963019p-2 }, { 0x1.571ed4aaf883dp+0, -0x1.b0b6832d4fca4p-2 },
  { 0x1.49539f0f010b0p+0, -0x1.7418b0a1fb77bp-2 }, { 0x1.3c995b0b80385p+0, -0x1.39de91a6dcf7bp-2 },
  { 0x1.30d190c8864a5p+0, -0x1.01d9bf3f2b631p-2 }, { 0x1.25e227b0b8ea0p+0, -0x1.97c1d1b3b7af0p-3 },
  { 0x1.1bb4a4a1a343fp+0, -0x1.2f9e393af3c9fp-3 }, { 0x1.12358f08ae5bap+0, -0x1.960cbbf788d5cp-4 },
  { 0x1.0953f419900a7p+0, -0x1.a6f9db6475fcep-5 }, { 0x1.0000000000000p+0, 0x0.0p+0 },
  { 0x1.e608cfd9a47acp-1, 0x1.338ca9f24f53dp-4 }, { 0x1.ca4b31f026aa0p-1, 0x1.476a9543891bap-3 },
  { 0x1.b2036576afce6p-1, 0x1.e840b4ac4e4d2p-3 }, { 0x1.9c2d163a1aa2dp-1, 0x1.40645f0c6651cp-2 },
  { 0x1.886e6037841edp-1, 0x1.88e9c2c1b9ff8p-2 }, { 0x1.767dcf5534862p-1, 0x1.ce0a44eb17bccp-2 },
};
static const double powf_poly[5] = { 0x1.27616c9496e0bp-2, -0x1.71969a075c67ap-2, 0x1.ec70a6ca7baddp-2, -0x1.7154748bef6c8p-1,
                                     0x1.71547652ab82bp+0 };
#define SIGN_BIAS (1 << (5 + 11))

static inline double log2_inline(uint32_t ix) {
  uint32_t tmp = ix - LOG_OFF;
  int i = (tmp >> (23 - 4)) % 16;
  uint32_t top = tmp & 0xff800000, iz = ix - top;
  int k = (int32_t)top >> 23;
  double invc = powf_tab[i][0], logc = powf_tab[i][1], z = (double)asfloat(iz);
  double r = z * invc - 1, y0 = logc + (double)k;
  const double* A = powf_poly;
  double r2 = r * r, y = A[0] * r + A[1], p = A[2] * r + A[3], r4 = r2 * r2, q = A[4] * r + y0;
  q = p * r2 + q;
  y = y * r4 + q;
  return y;
}

static int checkint(uint32_t iy) {   // 0: not an integer, 1: odd, 2: even
  int e = iy >> 23 & 0xff;
  if (e < 0x7f) return 0;
  if (e > 0x7f + 23) return 2;
  if (iy & ((1 << (0x7f + 23 - e)) - 1)) return 0;
  if (iy & (1 << (0x7f + 23 - e))) return 1;
  return 2;
}
static inline int zeroinfnan(uint32_t ix) { return 2 * ix - 1 >= 2u * 0x7f800000 - 1; }

float powf(float x, float y) {
  uint32_t sign_bias = 0, ix = asuint(x), iy = asuint(y);
  if (ix - 0x00800000 >= 0x7f800000 - 0x00800000 || zeroinfnan(iy)) {
    if (zeroinfnan(iy)) {
      if (2 * iy == 0) return 1.0f;
      if (ix == 0x3f800000) return 1.0f;
      if (2 * ix > 2u * 0x7f800000 || 2 * iy > 2u * 0x7f800000) return x + y;
      if (2 * ix == 2 * 0x3f800000) return 1.0f;
      if ((2 * ix < 2 * 0x3f800000) == !(iy & 0x80000000)) return 0.0f;
      return y * y;
    }
    if (zeroinfnan(ix)) {
      float x2 = x * x;
      if (ix & 0x80000000 && checkint(iy) == 1) x2 = -x2;
      return iy & 0x80000000 ? 1 / x2 : x2;
    }
    if (ix & 0x80000000) {
      int yint = checkint(iy);
      if (yint == 0) return NANF;
      if (yint == 1) sign_bias = SIGN_BIAS;
      ix &= 0x7fffffff;
    }
    if (ix < 0x00800000) {
      ix = asuint(x * 0x1p23f);
      ix &= 0x7fffffff;
      ix -= 23 << 23;
    }
  }
  double logx = log2_inline(ix), ylogx = y * logx;
  if ((asuint64(ylogx) >> 47 & 0xffff) >= asuint64(126.0) >> 47) {
    if (ylogx > 0x1.fffffffd1d571p+6) return sign_bias ? -INFF : INFF;
    if (ylogx <= -150.0) return sign_bias ? -0.0f : 0.0f;
  }
  return exp2_inline(ylogx, sign_bias);
}
