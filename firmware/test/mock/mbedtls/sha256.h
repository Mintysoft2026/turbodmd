// SHA-256 for the PC tests, with the ESP32 library's name and arguments
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
inline int mbedtls_sha256(const unsigned char* in, size_t n, unsigned char* out, int) {
  auto rr = [](uint32_t x, int k) { return x >> k | x << (32 - k); };
  static uint32_t K[64], H0[8]; static bool ready = false;
  if (!ready) {      // the constants are the first bits of the roots of the first primes
    int k = 0; for (int p = 2; k < 64; p++) { bool prime = true; for (int q = 2; q * q <= p; q++) if (p % q == 0) prime = false;
      if (!prime) continue; long double c = __builtin_cbrtl(p), s = __builtin_sqrtl(p);
      K[k] = (uint32_t)((c - (long)c) * 4294967296.0L); if (k < 8) H0[k] = (uint32_t)((s - (long)s) * 4294967296.0L); k++; }
    ready = true; }
  std::string m((const char*)in, n); m += (char)0x80; while (m.size() % 64 != 56) m += (char)0;
  for (int i = 7; i >= 0; i--) m += (char)((uint64_t)n * 8 >> (8 * i));
  uint32_t h[8]; memcpy(h, H0, sizeof(h));
  for (size_t at = 0; at < m.size(); at += 64) {
    uint32_t w[64], v[8]; memcpy(v, h, sizeof(v));
    for (int i = 0; i < 16; i++) { const uint8_t* b = (const uint8_t*)m.data() + at + i * 4; w[i] = b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = v[7] + (rr(v[4], 6) ^ rr(v[4], 11) ^ rr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i], t2 = (rr(v[0], 2) ^ rr(v[0], 13) ^ rr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      memmove(v + 1, v, 28); v[4] += t1; v[0] = t1 + t2; }
    for (int i = 0; i < 8; i++) h[i] += v[i];
  }
  for (int i = 0; i < 32; i++) out[i] = h[i / 4] >> (24 - 8 * (i % 4));
  return 0;
}
