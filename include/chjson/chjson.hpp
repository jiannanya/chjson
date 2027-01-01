#pragma once

// chjson: a small, header-only C++17 JSON library.
// Goals: fast enough in practice, strict JSON by default, high-quality errors.

#include <array>
#include <cassert>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <limits>
#include <map>
#include <memory_resource>
#include <memory>
#include <locale.h>
#include <locale>
#include <sstream>
#include <new>
#include <stdexcept>
#include <system_error>
#include <string>
#include <string_view>
#include <thread>
#include <future>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Config: floating-point parsing backend.
// Override by defining CHJSON_USE_FROM_CHARS_DOUBLE to 0/1 before including this header.
#ifndef CHJSON_USE_FROM_CHARS_DOUBLE
  #define CHJSON_USE_FROM_CHARS_DOUBLE 1
#endif

// Optional: use chfloat (vendored under chjson/another/chfloat) when available.
// This is typically much faster than strtod/std::from_chars on MSVC for JSON numbers.
//
// Back-compat: if you previously defined CHJSON_USE_FAST_FLOAT, it is treated as
// an alias for CHJSON_USE_CHFLOAT.
#ifndef CHJSON_USE_CHFLOAT
  #ifdef CHJSON_USE_FAST_FLOAT
    #define CHJSON_USE_CHFLOAT CHJSON_USE_FAST_FLOAT
  #else
    #define CHJSON_USE_CHFLOAT 1
  #endif
#endif

// Config: thread-local caches for single-shot parse(dom).
// These caches reduce heap churn for workloads that repeatedly call chjson::parse()
// (which constructs/destroys a document each time).
//
// Override by defining these macros before including this header.
#ifndef CHJSON_USE_TLS_PARSE_CACHE
  #define CHJSON_USE_TLS_PARSE_CACHE 1
#endif

// Max std::string capacity to cache per thread (bytes).
#ifndef CHJSON_TLS_PARSE_BUFFER_MAX
  #define CHJSON_TLS_PARSE_BUFFER_MAX (4u * 1024u * 1024u)
#endif

// Max arena committed bytes to cache per thread.
#ifndef CHJSON_TLS_PARSE_ARENA_MAX
  // Default raised to keep parse(dom) competitive for medium/large documents when
  // users call chjson::parse() in a tight loop (benchmarks, batch parsing, etc.).
  // Override this macro before including chjson.hpp to cap per-thread cached memory.
  #define CHJSON_TLS_PARSE_ARENA_MAX (16u * 1024u * 1024u)
#endif

// Max arena bytes to reserve up front for parse(dom).
// This is independent from CHJSON_TLS_PARSE_ARENA_MAX (which only controls the
// per-thread cache cap). Reserving too little for large number-heavy inputs can
// cause excessive monotonic growth and copying.
#ifndef CHJSON_PARSE_DOM_ARENA_RESERVE_MAX
  #define CHJSON_PARSE_DOM_ARENA_RESERVE_MAX (16u * 1024u * 1024u)
#endif

// Max MT-parse backing bytes to cache per thread.
// This backing stores per-thread monotonic allocations for the MT parse path.
#ifndef CHJSON_TLS_PARSE_MT_BACKING_MAX
  #define CHJSON_TLS_PARSE_MT_BACKING_MAX (16u * 1024u * 1024u)
#endif

// Max number of per-thread monotonic resources to cache per thread.
#ifndef CHJSON_TLS_PARSE_MT_RESOURCES_MAX
  #define CHJSON_TLS_PARSE_MT_RESOURCES_MAX 64u
#endif

// Config: parse(dom) fast path for inputs with no strings.
// When enabled, chjson::parse() may skip copying the full input buffer for JSON
// texts that contain no '"' characters, and will eagerly parse numbers.
// This primarily improves number-heavy workloads (e.g. Parse+sum(numbers)).
#ifndef CHJSON_PARSE_DOM_NO_STRING_FASTPATH
  #define CHJSON_PARSE_DOM_NO_STRING_FASTPATH 1
#endif

// Config: conservative thresholds for MT parse(dom).
// The MT parse path has overhead (span scan, task launch, extra alloc/init), so
// it should be reserved for large top-level containers.
//
// Override these macros before including this header to tune for your workload.
#ifndef CHJSON_PARSE_MT_MIN_BYTES
  #define CHJSON_PARSE_MT_MIN_BYTES (1024u * 1024u)
#endif

#ifndef CHJSON_PARSE_MT_MIN_SPANS
  #define CHJSON_PARSE_MT_MIN_SPANS 64u
#endif

// Minimum average bytes per top-level span. Helps avoid MT on many tiny elements.
#ifndef CHJSON_PARSE_MT_MIN_AVG_SPAN_BYTES
  #define CHJSON_PARSE_MT_MIN_AVG_SPAN_BYTES (2u * 1024u)
#endif

// Enable the portable word-at-a-time (SWAR) scan in the MT span splitter.
// This only affects the initial top-level span scan (used to decide MT splitting).
// The scan is portable and enabled by default; define CHJSON_PARSE_MT_SCAN_WORD=0
// to keep the scalar byte-at-a-time fallback. The pre-SWAR name
// CHJSON_PARSE_MT_SCAN_SIMD is accepted as an alias for compatibility.
#ifndef CHJSON_PARSE_MT_SCAN_WORD
  #ifdef CHJSON_PARSE_MT_SCAN_SIMD
    #define CHJSON_PARSE_MT_SCAN_WORD CHJSON_PARSE_MT_SCAN_SIMD
  #else
    #define CHJSON_PARSE_MT_SCAN_WORD 1
  #endif
#endif

// Automatic dumping should amortize scheduling across a substantial payload.
// Explicit dump_mt() keeps its caller-provided thresholds.
#ifndef CHJSON_DUMP_MT_MIN_ITEMS
  #define CHJSON_DUMP_MT_MIN_ITEMS 1024u
#endif
#ifndef CHJSON_DUMP_MT_MIN_BYTES
  #define CHJSON_DUMP_MT_MIN_BYTES (1024u * 1024u)
#endif

// Config: use chjson internal allocator for chjson-owned heap allocations.
// Disabled by default: the experimental page pool retains pages until process exit.
// This does NOT replace user allocations (e.g. std::string/std::vector in the legacy DOM).
// It targets hot internal allocations: arena blocks, MT-parse backing/resources, and
// owned number token storage.
#ifndef CHJSON_USE_INTERNAL_ALLOCATOR
  #define CHJSON_USE_INTERNAL_ALLOCATOR 0
#endif

// Max cached scratch capacity for long-number NUL-termination buffers (bytes, per thread).
// If a number token exceeds this, chjson will fall back to one-shot allocation instead of caching.
#ifndef CHJSON_TLS_LONG_NUMBER_SCRATCH_MAX
  #define CHJSON_TLS_LONG_NUMBER_SCRATCH_MAX (256u * 1024u)
#endif

#if CHJSON_USE_CHFLOAT
  #if defined(__has_include)
    #if __has_include(<chfloat/chfloat.h>)
      #include <chfloat/chfloat.h>
      #define CHJSON_HAS_CHFLOAT 1
    #else
      #define CHJSON_HAS_CHFLOAT 0
    #endif
  #else
    #define CHJSON_HAS_CHFLOAT 0
  #endif
#else
  #define CHJSON_HAS_CHFLOAT 0
#endif

namespace chjson {

enum class error_code {
  ok = 0,
  unexpected_eof,
  invalid_value,
  invalid_number,
  invalid_string,
  invalid_escape,
  invalid_unicode_escape,
  invalid_utf16_surrogate,
  expected_colon,
  expected_comma_or_end,
  expected_key_string,
  trailing_characters,
  nesting_too_deep,
  out_of_memory
};

struct error {
  error_code code{error_code::ok};
  std::size_t offset{0};
  std::size_t line{1};
  std::size_t column{1};

  constexpr explicit operator bool() const noexcept { return code != error_code::ok; }
};

namespace detail {

// Reducing short blocks in byte lanes avoids widening every match to size_t.
inline std::size_t count_byte(const char* data, std::size_t size, char needle) noexcept {
  std::size_t count = 0;
  while (size >= 64) {
    unsigned char matches = 0;
    for (unsigned i = 0; i < 64; ++i) matches += static_cast<unsigned char>(data[i] == needle);
    count += matches;
    data += 64;
    size -= 64;
  }
  for (std::size_t i = 0; i < size; ++i) count += data[i] == needle;
  return count;
}

inline bool is_ws(char c) noexcept {
  return c == ' ' || c == '\n' || c == '\r' || c == '\t';
}

// -----------------------------
// Portable SWAR byte scanning
// -----------------------------
// These helpers classify eight input bytes at a time using only fixed-width
// unsigned integer arithmetic. They intentionally contain no target-specific
// intrinsics, no inline assembly and no `#ifdef` on the instruction set, so the
// same fast path is used on every architecture chjson is compiled for (x86,
// x86-64, ARM32, AArch64, RISC-V, ...).
//
// Every mask below is built out of per-byte *high bits*: bit (8*k + 7) of the
// result describes the byte at lane k of the word. The predicates are exact for
// every lane individually and never carry or borrow across lane boundaries, so
// they are safe to combine with |, ~ and &, and the lowest set bit is always
// the first matching byte in memory order. That in turn means complements are
// meaningful (needed by skip_ws()) and the scanners below need no fix-ups.
//
// Lane index -> memory offset conversion is resolved explicitly so the helpers
// are correct on both little- and big-endian targets; `swar_little_endian()` is
// constant-folded away by the optimizer.

inline constexpr std::uint64_t swar_high_bits = 0x8080808080808080ull;
inline constexpr std::uint64_t swar_low_bits = 0x0101010101010101ull;
inline constexpr std::uint64_t swar_lane_low7 = 0x7F7F7F7F7F7F7F7Full;

inline std::uint64_t swar_splat(unsigned char b) noexcept {
  return swar_low_bits * static_cast<std::uint64_t>(b);
}

inline std::uint64_t swar_load(const char* p) noexcept {
  std::uint64_t w = 0;
  // memcpy keeps the load alignment- and aliasing-safe on every target; compilers
  // lower it to a single unaligned word load where the ISA allows it.
  std::memcpy(&w, p, sizeof(w));
  return w;
}

inline void swar_store(char* p, std::uint64_t w) noexcept {
  std::memcpy(p, &w, sizeof(w));
}

inline bool swar_little_endian() noexcept {
  const std::uint16_t probe = 1u;
  unsigned char first = 0;
  std::memcpy(&first, &probe, sizeof(first));
  return first == 1u;
}

inline unsigned swar_ctz64(std::uint64_t v) noexcept {
  if (v == 0) return 64u;
#if defined(__GNUC__) || defined(__clang__)
  return static_cast<unsigned>(__builtin_ctzll(v));
#else
  unsigned n = 0;
  while ((v & 1ull) == 0ull) {
    v >>= 1;
    ++n;
  }
  return n;
#endif
}

inline unsigned swar_clz64(std::uint64_t v) noexcept {
  if (v == 0) return 64u;
#if defined(__GNUC__) || defined(__clang__)
  return static_cast<unsigned>(__builtin_clzll(v));
#else
  unsigned n = 0;
  std::uint64_t mask = 0x8000000000000000ull;
  while ((v & mask) == 0ull) {
    mask >>= 1;
    ++n;
  }
  return n;
#endif
}

inline unsigned swar_popcount64(std::uint64_t v) noexcept {
#if defined(__GNUC__) || defined(__clang__)
  return static_cast<unsigned>(__builtin_popcountll(v));
#else
  // Portable SWAR population count (no intrinsics required).
  v = v - ((v >> 1) & 0x5555555555555555ull);
  v = (v & 0x3333333333333333ull) + ((v >> 2) & 0x3333333333333333ull);
  v = (v + (v >> 4)) & 0x0F0F0F0F0F0F0F0Full;
  return static_cast<unsigned>((v * swar_low_bits) >> 56);
#endif
}

// Memory offset (0..7) of the first lane whose high bit is set. `mask` must be nonzero.
//
// On little-endian targets the lowest-addressed byte occupies the lowest bits, so
// the first match is found with a count-trailing-zeros. On big-endian targets the
// highest bits describe the lowest addresses; a count-leading-zeros therefore
// already yields the memory offset (`clz >> 3`), without reversing the lanes.
inline std::size_t swar_first_byte(std::uint64_t mask) noexcept {
  if (swar_little_endian())
    return static_cast<std::size_t>(swar_ctz64(mask) >> 3);
  return static_cast<std::size_t>(swar_clz64(mask) >> 3);
}

// Exact per-lane zero test: high bit set in every byte of `x` that is zero.
//
// The `(x & 0x7F..) + 0x7F..` term can never carry out of a lane (max 0x7F +
// 0x7F = 0xFE), so there is no cross-lane contamination in either direction.
inline std::uint64_t swar_is_zero(std::uint64_t x) noexcept {
  return ~(((x & swar_lane_low7) + swar_lane_low7) | x) & swar_high_bits;
}

// Exact per-lane: high bit set in every byte equal to `b`.
inline std::uint64_t swar_eq(std::uint64_t v, unsigned char b) noexcept {
  return swar_is_zero(v ^ swar_splat(b));
}

// Exact per-lane: high bit set in every byte strictly less than `n` (1 <= n <= 128).
//
// Bytes with the top bit set are forced to "not less" by OR-ing `v & 0x80..`
// back in, and the remaining 7 bits plus (128 - n) cannot exceed 0xFE, so again
// there is no carry between lanes.
inline std::uint64_t swar_lt(std::uint64_t v, unsigned char n) noexcept {
  const std::uint64_t add = swar_splat(static_cast<unsigned char>(128u - n));
  return ~((v & swar_high_bits) | ((v & swar_lane_low7) + add)) & swar_high_bits;
}

// Exact per-lane: high bit set in every byte strictly greater than `n` (0 <= n <= 127).
inline std::uint64_t swar_gt(std::uint64_t v, unsigned char n) noexcept {
  const std::uint64_t add = swar_splat(static_cast<unsigned char>(127u - n));
  return ((v & swar_high_bits) | ((v & swar_lane_low7) + add)) & swar_high_bits;
}

// ---------------------------------------------------------------------------
// Reduced-operation mask variants.
// ---------------------------------------------------------------------------
// The classic borrow/carry formulations are one to two ALU ops cheaper than the
// exact ones above, but a borrow out of lane k (swar_eq_fast) or a carry into
// lane k (swar_gt_fast) can set a spurious bit in a *higher* lane. They are
// therefore safe only for callers that consume nothing but the position of the
// lowest set lane (or `!= 0`).
//
// The safety argument, used by every call site below:
//   * A spurious bit in lane i always requires a genuine match at some lane
//     k < i, so no spurious bit can appear below the first genuine match.
//   * The first genuine match at lane j itself is always reported, because
//     reaching lane j would require a borrow/carry produced by a genuine match
//     strictly below j, which contradicts j being first.
//   * A mask with no genuine match anywhere has no borrow/carry source, hence
//     no spurious bit, so `!= 0` tests stay exact.
//
// Do NOT complement these masks (a spurious bit becomes a false negative) and
// do NOT take a population count of them.
// On big-endian hosts the wrappers use exact masks, since the lowest numeric
// lane is the last byte in memory. The endian selection folds away at compile time.
// test/test_swar.cpp checks both the lowest-lane contract enforced here and the
// per-lane exactness of the variants above.

// High bit set in every byte equal to `b`, plus possible spurious bits above a match.
inline std::uint64_t swar_eq_fast(std::uint64_t v, unsigned char b,
                                 bool little_endian = swar_little_endian()) noexcept {
  // Borrow propagates toward higher bits, which precede the real match in
  // big-endian memory order. Exact masks retain the first-byte contract there.
  if (!little_endian) return swar_eq(v, b);
  const std::uint64_t x = v ^ swar_splat(b);
  return (x - swar_low_bits) & ~x & swar_high_bits;
}

// High bit set in every byte < `n` (1 <= n <= 128), plus possible bits above a match.
inline std::uint64_t swar_lt_fast(std::uint64_t v, unsigned char n,
                                 bool little_endian = swar_little_endian()) noexcept {
  if (!little_endian) return swar_lt(v, n);
  return (v - swar_splat(n)) & ~v & swar_high_bits;
}

// High bit set in every byte > `n` (0 <= n <= 127), plus possible bits above a match.
inline std::uint64_t swar_gt_fast(std::uint64_t v, unsigned char n,
                                 bool little_endian = swar_little_endian()) noexcept {
  if (!little_endian) return swar_gt(v, n);
  return ((v + swar_splat(static_cast<unsigned char>(127u - n))) | v) & swar_high_bits;
}

// High bit set in every byte with the top bit set (>= 0x80).
inline std::uint64_t swar_high_bytes(std::uint64_t v) noexcept {
  return v & swar_high_bits;
}

// Byte predicate fragments. Each one is exercised by test/test_swar.cpp against
// a scalar reference; swar_is_string_special_fast() and swar_needs_escape_fast()
// are the compositions used by the hot scanners today. The whitespace and digit
// fragments are kept for callers that need an exact/composable mask of their own
// (the default scanners use scalar loops for short runs, which measures faster).
inline std::uint64_t swar_is_json_ws_fast(std::uint64_t v) noexcept {
  return swar_eq_fast(v, ' ') | swar_eq_fast(v, '\n') | swar_eq_fast(v, '\r') | swar_eq_fast(v, '\t');
}

// Exact whitespace mask (per-lane exact, so complements are meaningful).
inline std::uint64_t swar_is_json_ws_exact(std::uint64_t v) noexcept {
  return swar_eq(v, ' ') | swar_eq(v, '\n') | swar_eq(v, '\r') | swar_eq(v, '\t');
}

inline std::uint64_t swar_is_non_digit_fast(std::uint64_t v) noexcept {
  return swar_lt_fast(v, '0') | swar_gt_fast(v, '9');
}

// `"`, `\\`, control bytes and UTF-8 lead/continuation bytes: every byte that
// ends the scan of an unescaped ASCII string body.
inline std::uint64_t swar_is_string_special_fast(std::uint64_t v) noexcept {
  return swar_eq_fast(v, '"') | swar_eq_fast(v, '\\') | swar_lt_fast(v, 0x20u) | swar_high_bytes(v);
}

// `"`, `\\` and control bytes: every byte that must be escaped on serialization.
inline std::uint64_t swar_needs_escape_fast(std::uint64_t v) noexcept {
  return swar_eq_fast(v, '"') | swar_eq_fast(v, '\\') | swar_lt_fast(v, 0x20u);
}

// Keep the block reduction out of successful token and container paths.
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void update_line_col(std::string_view s, std::size_t pos, std::size_t& line, std::size_t& col) {
  const auto prefix = s.substr(0, pos);
  if (prefix.size() >= 64) {
    const auto newlines = count_byte(prefix.data(), prefix.size(), '\n');
    line = newlines + 1;
    col = prefix.size() + 1;
    if (newlines) {
      // Skip a long suffix in words. Exact lane masks let us pick its last newline.
      const auto* data = prefix.data();
      auto i = prefix.size();
      if (data[i - 1] == '\n') {
        col = 1;
        return;
      }
      while (i >= 8) {
        i -= 8;
        const auto matches = swar_eq(swar_load(data + i), '\n');
        if (matches) {
          const auto from_end = swar_little_endian() ? swar_clz64(matches) : swar_ctz64(matches);
          col = prefix.size() - i - 7 + from_end / 8;
          return;
        }
      }
      while (data[--i] != '\n') {}
      col = prefix.size() - i;
    }
    return;
  }
  const auto newlines = count_byte(prefix.data(), prefix.size(), '\n');
  line = newlines + 1;
  col = newlines ? prefix.size() - prefix.rfind('\n') : prefix.size() + 1;
}

inline void skip_ws(const char* buf, std::size_t size, std::size_t& i) noexcept {
  // Extremely common case for compact JSON: no whitespace at the current position.
  // Scalar loop intentionally: pretty-printed runs are only a few bytes long, and
  // a word-at-a-time scan costs more than it saves on them. Long runs are still
  // linear and cheap.
  while (i < size && is_ws(buf[i])) ++i;
}

inline void skip_ws(std::string_view s, std::size_t& i) noexcept {
  skip_ws(s.data(), s.size(), i);
}

inline constexpr auto hex_digits = [] {
  std::array<signed char, 256> digits{};
  for (auto& d : digits) d = -1;
  for (int i = 0; i < 10; ++i) digits['0' + i] = static_cast<signed char>(i);
  for (int i = 0; i < 6; ++i)
    digits['A' + i] = digits['a' + i] = static_cast<signed char>(10 + i);
  return digits;
}();

inline int hex_val(char c) noexcept {
  return hex_digits[static_cast<unsigned char>(c)];
}

inline void append_utf8(std::string& out, std::uint32_t cp) {
  if (cp <= 0x7Fu) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else {
    out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
}

inline bool parse_u4_unsafe(const char* p, std::uint32_t& out_cp) noexcept {
  const int h0 = hex_val(p[0]);
  const int h1 = hex_val(p[1]);
  const int h2 = hex_val(p[2]);
  const int h3 = hex_val(p[3]);
  if ((h0 | h1 | h2 | h3) < 0) return false;
  out_cp = (static_cast<std::uint32_t>(h0) << 12) |
           (static_cast<std::uint32_t>(h1) << 8) |
           (static_cast<std::uint32_t>(h2) << 4) |
           static_cast<std::uint32_t>(h3);
  return true;
}

inline bool parse_u4(std::string_view s, std::size_t& i, std::uint32_t& out_cp) {
  if (i + 4 > s.size()) return false;
  std::uint32_t v = 0;
  if (!parse_u4_unsafe(s.data() + i, v)) return false;
  i += 4;
  out_cp = v;
  return true;
}

// Advance one well-formed UTF-8 scalar; reject overlong encodings and surrogates.
inline bool consume_utf8(const char* data, std::size_t size, std::size_t& pos) noexcept {
  const auto lead = static_cast<unsigned char>(data[pos]);
  const unsigned length = lead >= 0xC2 && lead <= 0xDF ? 2u :
                          lead >= 0xE0 && lead <= 0xEF ? 3u :
                          lead >= 0xF0 && lead <= 0xF4 ? 4u : 0u;
  if (!length || size - pos < length) return false;
  const auto second = static_cast<unsigned char>(data[pos + 1]);
  if ((lead == 0xE0 && second < 0xA0) || (lead == 0xED && second >= 0xA0) ||
      (lead == 0xF0 && second < 0x90) || (lead == 0xF4 && second >= 0x90)) return false;
  for (unsigned k = 1; k < length; ++k)
    if ((static_cast<unsigned char>(data[pos + k]) & 0xC0) != 0x80) return false;
  pos += length;
  return true;
}

template<unsigned Width, bool FullRange = false>
inline std::size_t skip_utf8_groups(const char* data, std::size_t size, std::size_t pos) noexcept {
  constexpr unsigned scalars = 16;
  constexpr unsigned bytes = Width * scalars;
  while (size - pos >= bytes) {
    unsigned char invalid = 0;
    for (unsigned i = 0; i < scalars; ++i) {
      const auto* p = reinterpret_cast<const unsigned char*>(data + pos + i * Width);
      if constexpr (Width == 2) {
        invalid |= static_cast<unsigned char>((p[0] < 0xC2) | (p[0] > 0xDF));
      } else if constexpr (Width == 3 && FullRange) {
        invalid |= static_cast<unsigned char>(((p[0] & 0xF0) != 0xE0) |
            ((p[0] == 0xE0) & (p[1] < 0xA0)) | ((p[0] == 0xED) & (p[1] >= 0xA0)));
      } else if constexpr (Width == 3) {
        // Other three-byte leads need only the ordinary continuation check.
        invalid |= static_cast<unsigned char>((p[0] < 0xE1) | (p[0] > 0xEF) | (p[0] == 0xED));
      } else {
        invalid |= static_cast<unsigned char>((p[0] < 0xF0) | (p[0] > 0xF4) |
            ((p[0] == 0xF0) & (p[1] < 0x90)) | ((p[0] == 0xF4) & (p[1] >= 0x90)));
      }
      for (unsigned j = 1; j < Width; ++j)
        invalid |= static_cast<unsigned char>((p[j] & 0xC0) != 0x80);
    }
    if (invalid) break;
    pos += bytes;
  }
  return pos;
}

inline bool consume_utf8_run(const char* data, std::size_t size, std::size_t& pos) noexcept {
  // Probe homogeneous runs once at entry. Mixed-width text then uses the
  // scalar validator, which also identifies the exact first invalid scalar.
  if (pos < size && size - pos >= 32) {
    const auto lead = static_cast<unsigned char>(data[pos]);
    if (lead >= 0xC2 && lead <= 0xDF && (static_cast<unsigned char>(data[pos + 2]) & 0xE0) == 0xC0)
      pos = skip_utf8_groups<2>(data, size, pos);
    else if ((lead & 0xF0) == 0xE0 && (static_cast<unsigned char>(data[pos + 3]) & 0xF0) == 0xE0) {
      if (lead == 0xED || lead == 0xE0) pos = skip_utf8_groups<3, true>(data, size, pos);
      else pos = skip_utf8_groups<3>(data, size, pos);
    } else if (lead >= 0xF0 && lead <= 0xF4 && (static_cast<unsigned char>(data[pos + 4]) & 0xF8) == 0xF0)
      pos = skip_utf8_groups<4>(data, size, pos);
  }
  while (pos < size) {
    const auto first = static_cast<unsigned char>(data[pos]);
    if (first < 0x80) return true; // ASCII ends the run
    const std::size_t remaining = size - pos;

    // Fast path for three-byte BMP text. Leads E0 and ED carry extra second-byte
    // restrictions (overlong / surrogate ranges) and use the general path.
    if (remaining >= 3 && first >= 0xE0 && first <= 0xEF && first != 0xE0 && first != 0xED) {
      const auto b1 = static_cast<unsigned char>(data[pos + 1]);
      const auto b2 = static_cast<unsigned char>(data[pos + 2]);
      if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
        pos += 3;
        continue;
      }
    }

    // Fast path: two-byte sequence (Latin-1 supplement and friends).
    if (remaining >= 2 && first >= 0xC2 && first <= 0xDF) {
      const auto b1 = static_cast<unsigned char>(data[pos + 1]);
      if ((b1 & 0xC0) == 0x80) {
        pos += 2;
        continue;
      }
    }

    // Fast path: four-byte sequence (supplementary planes, emoji). F0 requires a
    // second byte >= 0x90 and F4 one <= 0x8F (overlong / out-of-range forms).
    if (remaining >= 4 && first >= 0xF0 && first <= 0xF4) {
      const auto b1 = static_cast<unsigned char>(data[pos + 1]);
      const auto b2 = static_cast<unsigned char>(data[pos + 2]);
      const auto b3 = static_cast<unsigned char>(data[pos + 3]);
      if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80 &&
          (first != 0xF0 || b1 >= 0x90) && (first != 0xF4 || b1 <= 0x8F)) {
        pos += 4;
        continue;
      }
    }

    if (!consume_utf8(data, size, pos)) return false;
  }
  return true;
}

// Scalar classification uses one lookup for ordinary bytes, controls and UTF-8.
inline constexpr auto string_special_bytes = [] {
  std::array<unsigned char, 256> table{};
  for (unsigned c = 0; c < 256; ++c)
    table[c] = static_cast<unsigned char>(c == '"' || c == '\\' || c < 0x20 || c >= 0x80);
  return table;
}();

// A fixed-size reduction lets the compiler check long spans in parallel.
template<unsigned Bytes, bool Parsing>
inline bool plain_string_block(const char* data) noexcept {
  unsigned char special = 0;
  for (unsigned j = 0; j < Bytes; ++j) {
    const auto c = static_cast<unsigned char>(data[j]);
    special |= static_cast<unsigned char>((c == '"') | (c == '\\') |
                                         (c < 0x20) | (Parsing && c >= 0x80));
  }
  return special == 0;
}

// Find the next quote, escape, control byte or UTF-8 byte. Never read past size,
// including when the input is a string_view without padding or a terminator.
// Keep short strings in the caller even when the long-run loop is unrolled.
#if defined(_MSC_VER)
__forceinline
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((always_inline)) inline
#else
inline
#endif
std::size_t scan_string_special(const char* data, std::size_t size, std::size_t pos) noexcept {
  // Scalar-first: callers frequently resume right at the byte that ended the
  // previous run (a quote or a backslash in escape-dense strings), and short
  // runs of plain bytes are cheaper to peel scalar than to probe with a word.
  if (pos >= size) return pos;
  {
    const auto c = static_cast<unsigned char>(data[pos]);
    if (string_special_bytes[c] != 0) return pos;
  }

  // Continue word scanning after a plain first word. If it already contains
  // a special byte, finish the short run with scalar classification.
  if (size - pos >= 8 && swar_is_string_special_fast(swar_load(data + pos)) == 0ull) {
    pos += 8;
    while (size - pos >= 16) {
      const auto first = swar_is_string_special_fast(swar_load(data + pos));
      if (first) return pos + swar_first_byte(first);
      const auto second = swar_is_string_special_fast(swar_load(data + pos + 8));
      if (second) return pos + 8 + swar_first_byte(second);
      pos += 16;
      while (size - pos >= 32 && plain_string_block<32, true>(data + pos)) pos += 32;
    }
    while (size - pos >= 8) {
      const std::uint64_t m = swar_is_string_special_fast(swar_load(data + pos));
      if (m != 0ull) return pos + swar_first_byte(m);
      pos += 8;
    }
  } else {
    ++pos; // The first byte was already checked above.
  }
  while (pos < size) {
    const auto c = static_cast<unsigned char>(data[pos]);
    if (string_special_bytes[c] != 0) break;
    ++pos;
  }
  return pos;
}

// Compact objects often have a plain key immediately followed by a
// colon. On a miss the caller retains the opening quote for full validation.
inline bool short_object_key(const char* data, std::size_t size, std::size_t& pos,
                             std::string_view& key) noexcept {
  const auto start = pos + 1;
  if (size - start < 9) return false;
  auto word_pos = start;
  auto mask = swar_is_string_special_fast(swar_load(data + word_pos));
  if (!mask) {
    // Common field names can span more than one word. Bound speculative work
    // when a long or escaped name needs the parser's full validation.
    do {
      word_pos += 8;
      if (size - word_pos < 9 || word_pos - start == 32) return false;
      mask = swar_is_string_special_fast(swar_load(data + word_pos));
    } while (!mask);
  }
  const auto end = word_pos + swar_first_byte(mask);
  const auto len = end - start;
  if (data[end] != '"' || data[end + 1] != ':') return false;
  key = std::string_view(data + start, len);
  pos = end + 2;
  return true;
}

template<class Parser>
inline bool parse_full_key(Parser& parser, std::string_view& key, error& e) {
  if (!parser.parse_string(key, e)) return false;
  skip_ws(parser.buf, parser.size, parser.i);
  if (parser.i >= parser.size) {
    parser.set_error(e, error_code::unexpected_eof);
    return false;
  }
  if (parser.buf[parser.i] != ':') {
    parser.set_error(e, error_code::expected_colon);
    return false;
  }
  ++parser.i;
  return true;
}

inline bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

// Advance `p` to the first byte at or after `p` that is not an ASCII digit.
// `p` must be <= size.
//
// Peel short runs before using word classification for long mantissas/exponents.
inline std::size_t scan_digits(const char* buf, std::size_t size, std::size_t p) noexcept {
  for (unsigned k = 0; k < 4; ++k) {
    if (p == size || !is_digit(buf[p])) return p;
    ++p;
  }
  while (size - p >= 8) {
    const auto mask = swar_is_non_digit_fast(swar_load(buf + p));
    if (mask) return p + swar_first_byte(mask);
    p += 8;
  }
  while (p < size && is_digit(buf[p])) ++p;
  return p;
}

// Combine eight validated digits in independent pairs, then groups of four.
// Each intermediate fits its lane, so multiplication cannot contaminate a neighbor.
inline std::uint64_t accumulate_eight_digits(std::uint64_t word,
                                             bool little_endian = swar_little_endian()) noexcept {
  word &= 0x0F0F0F0F0F0F0F0Full;
  if (little_endian) {
    word = (word * 10u + (word >> 8)) & 0x00FF00FF00FF00FFull;
    word = (word * 100u + (word >> 16)) & 0x0000FFFF0000FFFFull;
    word = (word * 10000u + (word >> 32)) & 0xFFFFFFFFull;
  } else {
    word = ((word >> 8) * 10u + word) & 0x00FF00FF00FF00FFull;
    word = ((word >> 16) * 100u + word) & 0x0000FFFF0000FFFFull;
    word = ((word >> 32) * 10000u + word) & 0xFFFFFFFFull;
  }
  return word;
}

// Convert up to 19 validated ASCII digits without per-digit overflow bookkeeping.
inline std::uint64_t accumulate_digits(const char* buf, std::size_t begin, std::size_t end) noexcept {
  std::uint64_t acc = 0;
  while (end - begin >= 8) {
    acc = acc * 100000000u + accumulate_eight_digits(swar_load(buf + begin));
    begin += 8;
  }
  for (std::size_t k = begin; k < end; ++k)
    acc = acc * 10u + static_cast<std::uint64_t>(buf[k] - '0');
  return acc;
}


// -----------------------------
// Internal allocator (mimalloc-inspired)
// -----------------------------
// Design goals (for chjson internal usage):
// - Very fast for small, frequent allocations.
// - Thread-local fast path (no atomics) with occasional global refill/drain.
// - No per-allocation headers; deallocate requires the size+alignment (known at call sites).
// - Large allocations fall back to aligned ::operator new/delete.
//
// This allocator is intentionally minimal and only used where chjson knows the size.
// It is NOT a general-purpose replacement for global new/delete.

inline constexpr bool chjson_is_pow2(std::size_t x) noexcept {
  return x != 0 && (x & (x - 1)) == 0;
}

inline std::size_t chjson_round_up_pow2(std::size_t x) noexcept {
  // Round up to next power-of-two, with a minimum of 8.
  if (x <= 8) return 8;
  --x;
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
#if SIZE_MAX > 0xFFFFFFFFu
  x |= x >> 32;
#endif
  return x + 1;
}

struct chjson_internal_allocator {
  static constexpr std::size_t k_small_min = 8;
  static constexpr std::size_t k_small_max = 4096;
  static constexpr std::size_t k_page_size = 64u * 1024u;
  static constexpr std::size_t k_page_align = 64u; // used only for alignment math; page allocation itself is unaligned
  static constexpr unsigned k_num_classes = 10; // 8..4096 (powers of two)
  static constexpr unsigned k_local_flush_threshold = 256;
  static constexpr unsigned k_local_flush_batch = 128;

  // One global per size class.
  inline static std::atomic<void*> g_free[k_num_classes];
  inline static std::atomic<void*> g_pages{nullptr};

  // One TLS per size class.
  inline static thread_local void* tls_free[k_num_classes];
  inline static thread_local unsigned tls_count[k_num_classes];

  static unsigned size_to_class(std::size_t size_pow2) noexcept {
    // size_pow2 in {8,16,...,4096}
    unsigned idx = 0;
    std::size_t v = size_pow2;
    while (v > k_small_min) {
      v >>= 1;
      ++idx;
    }
    return idx;
  }

  static void push_global(unsigned idx, void* p) noexcept {
    void* head = g_free[idx].load(std::memory_order_relaxed);
    do {
      *reinterpret_cast<void**>(p) = head;
    } while (!g_free[idx].compare_exchange_weak(head, p, std::memory_order_release, std::memory_order_relaxed));
  }

  static void push_global_list(unsigned idx, void* list_head) noexcept {
    if (!list_head) return;
    // Find tail.
    void* tail = list_head;
    while (void* next = *reinterpret_cast<void**>(tail)) tail = next;

    void* head = g_free[idx].load(std::memory_order_relaxed);
    do {
      *reinterpret_cast<void**>(tail) = head;
    } while (!g_free[idx].compare_exchange_weak(head, list_head, std::memory_order_release, std::memory_order_relaxed));
  }

  static void* pop_local(unsigned idx) noexcept {
    void* p = tls_free[idx];
    if (!p) return nullptr;
    tls_free[idx] = *reinterpret_cast<void**>(p);
    --tls_count[idx];
    return p;
  }

  static void push_local(unsigned idx, void* p) noexcept {
    *reinterpret_cast<void**>(p) = tls_free[idx];
    tls_free[idx] = p;
    ++tls_count[idx];

    if (tls_count[idx] > k_local_flush_threshold) {
      // Detach a small batch and publish to global.
      void* batch = tls_free[idx];
      void* cur = batch;
      unsigned n = 1;
      while (cur && n < k_local_flush_batch) {
        cur = *reinterpret_cast<void**>(cur);
        ++n;
      }
      if (cur) {
        void* rest = *reinterpret_cast<void**>(cur);
        *reinterpret_cast<void**>(cur) = nullptr;
        tls_free[idx] = rest;
        tls_count[idx] -= n;
        push_global_list(idx, batch);
      }
    }
  }

  static void push_local_noflush(unsigned idx, void* p) noexcept {
    *reinterpret_cast<void**>(p) = tls_free[idx];
    tls_free[idx] = p;
    ++tls_count[idx];
  }

  static void refill_from_global(unsigned idx) noexcept {
    void* list = g_free[idx].exchange(nullptr, std::memory_order_acquire);
    if (!list) return;
    // Count and prepend.
    unsigned n = 0;
    void* tail = list;
    while (void* next = *reinterpret_cast<void**>(tail)) {
      tail = next;
      ++n;
    }
    ++n;
    *reinterpret_cast<void**>(tail) = tls_free[idx];
    tls_free[idx] = list;
    tls_count[idx] += n;
  }

  static void alloc_new_page_for_class(unsigned idx, std::size_t block_size) {
    // Allocate a fresh page and carve it into blocks for this size class.
    void* page = ::operator new(k_page_size);

    // Track pages for optional cleanup at exit.
    void* pages_head = g_pages.load(std::memory_order_relaxed);
    do {
      *reinterpret_cast<void**>(page) = pages_head;
    } while (!g_pages.compare_exchange_weak(pages_head, page, std::memory_order_release, std::memory_order_relaxed));

    std::byte* p = reinterpret_cast<std::byte*>(page);
    std::byte* start = p + sizeof(void*);
    // Align start to block_size.
    const std::uintptr_t s = reinterpret_cast<std::uintptr_t>(start);
    const std::uintptr_t aligned = (s + (block_size - 1)) & ~(static_cast<std::uintptr_t>(block_size) - 1u);
    start = reinterpret_cast<std::byte*>(aligned);
    std::size_t avail = k_page_size - static_cast<std::size_t>(start - p);
    const std::size_t count = avail / block_size;
    if (count == 0) {
      throw std::bad_alloc();
    }

    // Push all blocks onto TLS free list.
    for (std::size_t i = 0; i < count; ++i) {
      void* b = start + i * block_size;
      push_local_noflush(idx, b);
    }
  }

  static void* allocate(std::size_t bytes, std::size_t alignment) {
    if (bytes == 0) bytes = 1;
    if (alignment == 0) alignment = alignof(std::max_align_t);
    if (!chjson_is_pow2(alignment)) throw std::bad_alloc();

#if CHJSON_USE_INTERNAL_ALLOCATOR
    std::size_t need = bytes < alignment ? alignment : bytes;
    if (need <= k_small_max) {
      const std::size_t block = chjson_round_up_pow2(need);
      const unsigned idx = size_to_class(block);
      if (void* p = pop_local(idx)) return p;
      refill_from_global(idx);
      if (void* p = pop_local(idx)) return p;
      alloc_new_page_for_class(idx, block);
      if (void* p = pop_local(idx)) return p;
      throw std::bad_alloc();
    }
#endif

    // Large fallback.
    if (alignment <= alignof(std::max_align_t)) {
      return ::operator new(bytes);
    }

    // Portable aligned allocation fallback (stores original pointer just before aligned block).
    const auto max_size = (std::numeric_limits<std::size_t>::max)();
    if (alignment > max_size - sizeof(void*) || bytes > max_size - alignment - sizeof(void*)) throw std::bad_alloc();
    const std::size_t over = bytes + alignment + sizeof(void*);
    void* raw = ::operator new(over);
    std::uintptr_t p = reinterpret_cast<std::uintptr_t>(raw) + sizeof(void*);
    std::uintptr_t aligned = (p + (alignment - 1)) & ~(static_cast<std::uintptr_t>(alignment) - 1u);
    void* out = reinterpret_cast<void*>(aligned);
    *(reinterpret_cast<void**>(out) - 1) = raw;
    return out;
  }

  static void deallocate(void* p, std::size_t bytes, std::size_t alignment) noexcept {
    if (!p) return;
    if (bytes == 0) bytes = 1;
    if (alignment == 0) alignment = alignof(std::max_align_t);
    if (!chjson_is_pow2(alignment)) {
      // Should never happen in chjson; avoid UB.
      ::operator delete(p);
      return;
    }

#if CHJSON_USE_INTERNAL_ALLOCATOR
    std::size_t need = bytes < alignment ? alignment : bytes;
    if (need <= k_small_max) {
      const std::size_t block = chjson_round_up_pow2(need);
      const unsigned idx = size_to_class(block);
      push_local(idx, p);
      return;
    }
#endif

    if (alignment <= alignof(std::max_align_t)) {
      ::operator delete(p);
      return;
    }

    void* raw = *(reinterpret_cast<void**>(p) - 1);
    ::operator delete(raw);
  }

  ~chjson_internal_allocator() noexcept {
    // Best-effort cleanup of pages allocated by the small-object pools.
    // This runs at program exit; it does not attempt to synchronize with
    // concurrent allocations.
    void* page = g_pages.exchange(nullptr, std::memory_order_acquire);
    while (page) {
      void* next = *reinterpret_cast<void**>(page);
      ::operator delete(page);
      page = next;
    }
  }
};

// One program-wide allocator state (single instance across TUs).
inline chjson_internal_allocator g_chjson_internal_allocator_state;

inline void* chjson_allocate(std::size_t bytes, std::size_t alignment) {
  (void)g_chjson_internal_allocator_state;
  return chjson_internal_allocator::allocate(bytes, alignment);
}

inline void chjson_deallocate(void* p, std::size_t bytes, std::size_t alignment) noexcept {
  (void)g_chjson_internal_allocator_state;
  chjson_internal_allocator::deallocate(p, bytes, alignment);
}

template <class T>
inline T* chjson_allocate_n(std::size_t n) {
  if (n == 0) return nullptr;
  if (n > (std::numeric_limits<std::size_t>::max)() / sizeof(T)) throw std::bad_alloc();
  const std::size_t bytes = sizeof(T) * n;
  return static_cast<T*>(chjson_allocate(bytes, alignof(T)));
}

template <class T>
inline void chjson_deallocate_n(T* p, std::size_t n) noexcept {
  if (!p) return;
  const std::size_t bytes = sizeof(T) * n;
  chjson_deallocate(static_cast<void*>(p), bytes, alignof(T));
}

struct chjson_sized_byte_deleter {
  std::size_t size{0};
  void operator()(std::byte* p) const noexcept {
    if (!p) return;
    chjson_deallocate(p, size, alignof(std::max_align_t));
  }
};

using chjson_byte_ptr = std::unique_ptr<std::byte, chjson_sized_byte_deleter>;

struct chjson_long_number_scratch {
  char* buf{nullptr};
  std::size_t cap{0};

  ~chjson_long_number_scratch() noexcept {
    if (buf) {
      chjson_deallocate(buf, cap, alignof(char));
      buf = nullptr;
      cap = 0;
    }
  }

  char* ensure(std::size_t need) {
    if (need <= cap) return buf;

    // Do not cache absurdly large buffers per thread.
    constexpr std::size_t max_cached = static_cast<std::size_t>(CHJSON_TLS_LONG_NUMBER_SCRATCH_MAX);
    if (need > max_cached) return nullptr;

    // Grow to next power-of-two for amortized behavior.
    std::size_t new_cap = chjson_round_up_pow2(need);
    if (new_cap > max_cached) new_cap = max_cached;

    char* nb = static_cast<char*>(chjson_allocate(new_cap, alignof(char)));
    if (buf) {
      chjson_deallocate(buf, cap, alignof(char));
    }
    buf = nb;
    cap = new_cap;
    return buf;
  }
};

inline chjson_long_number_scratch& long_number_scratch() {
  thread_local chjson_long_number_scratch s;
  return s;
}

struct dump_mt_context {
  std::vector<std::string> chunks;
  std::vector<std::future<void>> futures;
};
inline dump_mt_context& dump_context_stash() {
  thread_local dump_mt_context context;
  return context;
}

template <class Futures>
struct future_join_guard {
  Futures& futures;
  std::size_t count;
  ~future_join_guard() {
    for (std::size_t i = 0; i < count; ++i)
      if (futures[i].valid()) futures[i].wait();
  }
};

template <class T>
class internal_array {
public:
  internal_array() = default;

  explicit internal_array(std::size_t n) : p_(nullptr), n_(n) {
    if (n_ == 0) return;
    p_ = static_cast<T*>(chjson_allocate(sizeof(T) * n_, alignof(T)));
    std::size_t i = 0;
    try {
      for (; i < n_; ++i) {
        ::new (static_cast<void*>(p_ + i)) T;
      }
    } catch (...) {
      for (std::size_t j = 0; j < i; ++j) (p_ + j)->~T();
      chjson_deallocate(p_, sizeof(T) * n_, alignof(T));
      p_ = nullptr;
      n_ = 0;
      throw;
    }
  }

  internal_array(const internal_array&) = delete;
  internal_array& operator=(const internal_array&) = delete;

  internal_array(internal_array&& o) noexcept : p_(o.p_), n_(o.n_) {
    o.p_ = nullptr;
    o.n_ = 0;
  }

  internal_array& operator=(internal_array&& o) noexcept {
    if (this == &o) return *this;
    reset();
    p_ = o.p_;
    n_ = o.n_;
    o.p_ = nullptr;
    o.n_ = 0;
    return *this;
  }

  ~internal_array() { reset(); }

  void reset() noexcept {
    if (!p_) {
      n_ = 0;
      return;
    }
    for (std::size_t i = 0; i < n_; ++i) (p_ + i)->~T();
    chjson_deallocate(p_, sizeof(T) * n_, alignof(T));
    p_ = nullptr;
    n_ = 0;
  }

  T* get() noexcept { return p_; }
  const T* get() const noexcept { return p_; }
  std::size_t size() const noexcept { return n_; }

  T& operator[](std::size_t i) noexcept { return p_[i]; }
  const T& operator[](std::size_t i) const noexcept { return p_[i]; }

private:
  T* p_{nullptr};
  std::size_t n_{0};
};

struct number_value {
  // Keep both: integers preserve round-trip and allow fast integer APIs.
  // If `is_int == false`, use `d`.
  bool is_int{false};
  std::int64_t i{0};
  double d{0.0};
};

struct owned_number_value {
  // For non-integers, keep the original token for fast dump and lazy double parse.
  // If raw token is empty, use `d`.
  std::int64_t i{0};
  mutable double d{0.0};

  // Compact small-string storage for raw number tokens.
  // Avoids heap allocations for common tokens without bloating value size.
  static constexpr std::size_t kInlineRawCap = 32;

  union {
    char raw_inline[kInlineRawCap];
    char* raw_heap;
  };

  // Keep small fields at the end to minimize padding.
  std::uint32_t raw_len{0};
  bool is_int{false};
  mutable bool has_double{false};
  bool raw_is_heap{false};

  owned_number_value() noexcept : raw_inline{} {}

  owned_number_value(const owned_number_value& other)
      : i(other.i), d(other.d), raw_inline{}, raw_len(other.raw_len), is_int(other.is_int), has_double(other.has_double), raw_is_heap(false) {
    if (other.raw_len == 0) return;
    if (other.raw_is_heap) {
      raw_is_heap = true;
      raw_heap = static_cast<char*>(chjson_allocate(static_cast<std::size_t>(raw_len), alignof(char)));
      std::memcpy(raw_heap, other.raw_heap, raw_len);
      return;
    }
    std::memcpy(raw_inline, other.raw_inline, raw_len);
  }

  owned_number_value& operator=(const owned_number_value& other) {
    if (this != &other) {
      owned_number_value copy(other);
      *this = std::move(copy);
    }
    return *this;
  }

  owned_number_value(owned_number_value&& other) noexcept
      : i(other.i), d(other.d), raw_inline{}, raw_len(other.raw_len), is_int(other.is_int), has_double(other.has_double), raw_is_heap(other.raw_is_heap) {
    if (raw_len == 0) {
      raw_is_heap = false;
      return;
    }
    if (raw_is_heap) {
      raw_heap = other.raw_heap;
      other.raw_heap = nullptr;
      other.raw_len = 0;
      other.raw_is_heap = false;
      return;
    }
    std::memcpy(raw_inline, other.raw_inline, raw_len);
    other.raw_len = 0;
  }

  owned_number_value& operator=(owned_number_value&& other) noexcept {
    if (this == &other) return *this;
    clear_raw();
    is_int = other.is_int;
    i = other.i;
    has_double = other.has_double;
    d = other.d;
    raw_len = other.raw_len;
    raw_is_heap = other.raw_is_heap;
    if (raw_len == 0) {
      raw_is_heap = false;
      return *this;
    }
    if (raw_is_heap) {
      raw_heap = other.raw_heap;
      other.raw_heap = nullptr;
      other.raw_len = 0;
      other.raw_is_heap = false;
      return *this;
    }
    std::memcpy(raw_inline, other.raw_inline, raw_len);
    other.raw_len = 0;
    other.raw_is_heap = false;
    return *this;
  }

  ~owned_number_value() { clear_raw(); }

  void clear_raw() noexcept {
    if (raw_is_heap) {
      chjson_deallocate(raw_heap, static_cast<std::size_t>(raw_len), alignof(char));
    }
    raw_is_heap = false;
    raw_len = 0;
  }

  [[nodiscard]] std::string_view raw_token() const noexcept {
    if (raw_len == 0) return {};
    if (raw_is_heap) return std::string_view(raw_heap, static_cast<std::size_t>(raw_len));
    return std::string_view(raw_inline, static_cast<std::size_t>(raw_len));
  }

  void set_raw(std::string_view token) {
    clear_raw();
    if (token.empty()) return;

    if (token.size() <= kInlineRawCap) {
      raw_is_heap = false;
      raw_len = static_cast<std::uint32_t>(token.size());
      std::memcpy(raw_inline, token.data(), token.size());
      return;
    }

    if (token.size() > (std::numeric_limits<std::uint32_t>::max)()) throw std::bad_alloc();
    char* storage = static_cast<char*>(chjson_allocate(token.size(), alignof(char)));
    std::memcpy(storage, token.data(), token.size());
    raw_heap = storage;
    raw_len = static_cast<std::uint32_t>(token.size());
    raw_is_heap = true;
  }
};

inline double strtod_c_locale(const char* text) {
#if defined(_WIN32)
  struct c_locale {
    _locale_t value{_create_locale(LC_NUMERIC, "C")};
    ~c_locale() { if (value) _free_locale(value); }
  };
  static const c_locale locale;
  if (!locale.value) throw std::bad_alloc();
  return _strtod_l(text, nullptr, locale.value);
#elif defined(__APPLE__) && defined(LC_C_LOCALE)
  // Darwin provides the immutable C locale directly. Sharing a newlocale()
  // object among workers adds contention to concurrent decimal conversion.
  return strtod_l(text, nullptr, LC_C_LOCALE);
#elif defined(__unix__) || defined(__APPLE__)
  struct c_locale {
    locale_t value{newlocale(LC_NUMERIC_MASK, "C", nullptr)};
    ~c_locale() { if (value) freelocale(value); }
  };
  static const c_locale locale;
  if (!locale.value) throw std::bad_alloc();
  return strtod_l(text, nullptr, locale.value);
#else
  std::istringstream input(text);
  input.imbue(std::locale::classic());
  double result = 0.0;
  input >> result;
  return result;
#endif
}

// Bounded overlapping words avoid a library memcpy call for short tokens.
inline void copy_token_bytes(char* dst, const char* src, std::size_t length) noexcept {
  if (length >= 4 && length <= 8) {
    std::memcpy(dst, src, 4);
    std::memcpy(dst + length - 4, src + length - 4, 4);
  } else if (length >= 9 && length <= 16) {
    std::memcpy(dst, src, 8);
    std::memcpy(dst + length - 8, src + length - 8, 8);
  } else if (length > 16 && length <= 32) {
    std::memcpy(dst, src, 16);
    std::memcpy(dst + length - 16, src + length - 16, 16);
  } else if (length > 32) {
    std::memcpy(dst, src, length);
  } else if (length != 0) {
    dst[0] = src[0];
    if (length >= 2) std::memcpy(dst + length - 2, src + length - 2, 2);
  }
}

// A bounded token can use the C backend directly when it lives in writable
// backing storage and its following byte can be restored after conversion.
#if !CHJSON_HAS_CHFLOAT && !(CHJSON_USE_FROM_CHARS_DOUBLE && defined(__cpp_lib_to_chars)) && \
    (defined(_WIN32) || defined(__unix__) || defined(__APPLE__))
inline constexpr bool use_direct_strtod = true;
#else
inline constexpr bool use_direct_strtod = false;
#endif

inline double parse_double(const char* first, const char* last) {
  const std::size_t len = static_cast<std::size_t>(last - first);

  // Fast path: chfloat.
#if CHJSON_HAS_CHFLOAT
  {
    double v = 0.0;
    auto r = chfloat::from_chars(first, last, v);
    if (r.ec == chfloat::errc::ok && r.ptr == last) return v;
  }
#endif

  // Backend choice:
  // - strtod: often quite fast on MSVC/Windows and very robust.
  // - from_chars: locale-free and allocation-free, but performance varies by STL.
  // Enable from_chars explicitly if it benchmarks better for your toolchain.
#if defined(CHJSON_USE_FROM_CHARS_DOUBLE) && CHJSON_USE_FROM_CHARS_DOUBLE
#if defined(__cpp_lib_to_chars)
  {
    double v = 0.0;
    auto r = std::from_chars(first, last, v, std::chars_format::general);
    if (r.ec == std::errc{} && r.ptr == last) return v;
  }
#endif
#endif

  // Fallback: token is not NUL-terminated; avoid heap alloc for typical short numbers.
  constexpr std::size_t kStackCap = 128;
  if (len < kStackCap) {
    char buf[kStackCap];
    copy_token_bytes(buf, first, len);
    buf[len] = '\0';
    return strtod_c_locale(buf);
  }

  // Long token fallback: avoid std::string heap allocation.
  // Prefer a reusable TLS scratch buffer (bounded) to avoid repeated alloc/free.
  const std::size_t need = len + 1;
  if (char* tmp = detail::long_number_scratch().ensure(need)) {
    if (len != 0) std::memcpy(tmp, first, len);
    tmp[len] = '\0';
    return strtod_c_locale(tmp);
  }

  // One-shot fallback for extremely large tokens.
  char* tmp = static_cast<char*>(detail::chjson_allocate(need, alignof(char)));
  const auto cleanup = [need](char* p) { detail::chjson_deallocate(p, need, alignof(char)); };
  std::unique_ptr<char, decltype(cleanup)> storage(tmp, cleanup);
  if (len != 0) std::memcpy(tmp, first, len);
  tmp[len] = '\0';
  const double v = strtod_c_locale(tmp);
  return v;
}

inline double parse_double(std::string_view token) {
  if (token.empty()) return 0.0;
  return parse_double(token.data(), token.data() + token.size());
}

// Long canonical JSON integers have no leading zeros. Keep the word conversion
// and signed boundary checks separate so common short numbers stay cheap to inline.
inline bool convert_long_integer_token(const char* buf, std::size_t begin, std::size_t end,
                                       bool neg, std::int64_t& out_i) noexcept {
  if (end - begin > 19) return false;
  const std::uint64_t acc = accumulate_digits(buf, begin, end);
  const auto max = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)());
  const auto limit = max + static_cast<std::uint64_t>(neg);
  if (acc > limit) return false;
  out_i = neg ? (acc == limit ? (std::numeric_limits<std::int64_t>::min)()
                              : -static_cast<std::int64_t>(acc))
              : static_cast<std::int64_t>(acc);
  return true;
}

// Convert a validated JSON integer digit run. Short numbers need no overflow
// bookkeeping; long numbers use word arithmetic and a single signed limit check.
inline bool convert_integer_token(const char* buf, std::size_t begin, std::size_t end,
                                  bool neg, std::int64_t& out_i) noexcept {
  if (end - begin > 7) return convert_long_integer_token(buf, begin, end, neg, out_i);
  std::uint64_t acc = 0;
  for (std::size_t k = begin; k < end; ++k)
    acc = acc * 10u + static_cast<std::uint64_t>(buf[k] - '0');
  out_i = neg ? -static_cast<std::int64_t>(acc) : static_cast<std::int64_t>(acc);
  return true;
}


// General number scan, shared by both number_value flavors. Integer digits are
// accumulated as they are validated; floating-point conversion remains optional.
struct number_scan_result {
  bool ok{false};
  bool neg{false};
  bool is_int{true};          // integer syntax, including out-of-range integers
  std::size_t digits_begin{0}; // first integer-part digit
  std::size_t digits_end{0};   // one past the last integer-part digit
  std::size_t end{0};          // one past the whole token
  std::int64_t integer{0};
  bool fits_int{false};       // integer is valid only when this is true
};

inline void scan_float_suffix(const char* buf, std::size_t size, std::size_t p,
                              number_scan_result& r) noexcept {
  r.is_int = false;
  if (p < size && buf[p] == '.') {
    ++p;
    if (p >= size || !is_digit(buf[p])) return;
    p = scan_digits(buf, size, p);
  }
  if (p < size && (buf[p] == 'e' || buf[p] == 'E')) {
    ++p;
    if (p >= size) return;
    if (buf[p] == '+' || buf[p] == '-') {
      ++p;
      if (p >= size) return;
    }
    if (!is_digit(buf[p])) return;
    p = scan_digits(buf, size, p);
  }
  r.end = p;
  r.ok = true;
}

// Finish an integer longer than the short prefix, including its optional
// fraction and exponent. Accumulate only while it could still fit int64_t.
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void scan_number_tail(const char* buf, std::size_t size, std::size_t p,
                             number_scan_result& r) noexcept {
  // The caller leaves a nonnegative, validated integer prefix in r.integer.
  std::uint64_t acc = static_cast<std::uint64_t>(r.integer);
  while (size - p >= 8) {
    const auto word = swar_load(buf + p);
    if (swar_is_non_digit_fast(word)) break;
    // A canonical run of at most 19 digits fits uint64_t. Longer runs still
    // need full grammar validation, but will be retained as raw number tokens.
    if (p - r.digits_begin <= 11) acc = acc * 100000000u + accumulate_eight_digits(word);
    p += 8;
  }
  while (p < size && is_digit(buf[p])) {
    if (p - r.digits_begin < 19) acc = acc * 10u + static_cast<unsigned>(buf[p] - '0');
    ++p;
  }
  r.digits_end = p;
  if (p < size && (buf[p] == '.' || buf[p] == 'e' || buf[p] == 'E')) {
    scan_float_suffix(buf, size, p, r);
    return;
  }
  r.end = p;
  r.ok = true;
  const auto max = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)());
  const auto limit = max + static_cast<std::uint64_t>(r.neg);
  r.fits_int = r.digits_end - r.digits_begin <= 19 && acc <= limit;
  if (r.fits_int) {
    r.integer = r.neg ? (acc == limit ? (std::numeric_limits<std::int64_t>::min)()
                                     : -static_cast<std::int64_t>(acc))
                      : static_cast<std::int64_t>(acc);
  }
}

// Validate -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)? and
// accumulate short integers during their first (and only) digit scan.
inline number_scan_result scan_number_token(const char* buf, std::size_t size, std::size_t i) noexcept {
  number_scan_result r;
  std::size_t p = i;
  if (p < size && buf[p] == '-') {
    r.neg = true;
    ++p;
  }
  if (p >= size || !is_digit(buf[p])) return r;
  r.digits_begin = p;
  r.integer = static_cast<unsigned>(buf[p++] - '0');
  if (r.integer == 0) {
    if (p < size && is_digit(buf[p])) return r;
  } else {
    if (size - p >= 7) {
      // The bound is known once for the whole prefix. Short numbers stop
      // on the first delimiter without a separate eight-byte digit probe.
      for (unsigned n = 0; n < 7; ++n) {
        const unsigned digit = static_cast<unsigned>(buf[p] - '0');
        if (digit > 9) break;
        r.integer = r.integer * 10 + digit;
        ++p;
      }
    } else {
      while (p < size && is_digit(buf[p]))
        r.integer = r.integer * 10 + static_cast<unsigned>(buf[p++] - '0');
    }
    if (p < size && is_digit(buf[p])) {
      scan_number_tail(buf, size, p, r);
      return r;
    }
  }
  r.digits_end = p;
  if (p < size && (buf[p] == '.' || buf[p] == 'e' || buf[p] == 'E')) {
    scan_float_suffix(buf, size, p, r);
    return r;
  }
  r.end = p;
  r.ok = true;
  r.fits_int = true;
  if (r.neg) r.integer = -r.integer;
  return r;
}

inline bool parse_number_general(const char* buf, std::size_t size, std::size_t& i, number_value& out, bool parse_fp = true) {
  // Integer conversion is already complete; floats and out-of-range integers
  // use the requested eager/lazy floating-point policy.
  const std::size_t start = i;
  if (i >= size) return false;

  const number_scan_result tok = scan_number_token(buf, size, i);
  if (!tok.ok) return false;
  i = tok.end;

  if (!tok.fits_int) {
    out.is_int = false;
    if (parse_fp) out.d = parse_double(buf + start, buf + tok.end);
    return true;
  }

  out.is_int = true;
  out.i = tok.integer;
  return true;
}



inline bool parse_number_general(const char* buf, std::size_t size, std::size_t& i, owned_number_value& out, bool parse_fp = true) {
  const std::size_t start = i;
  if (i >= size) return false;

  const number_scan_result tok = scan_number_token(buf, size, i);
  if (!tok.ok) return false;
  i = tok.end;
  const std::string_view token(buf + start, tok.end - start);

  auto set_raw = [&]() {
    out.set_raw(token);
  };
  auto set_double = [&]() {
    if (parse_fp) {
      out.d = parse_double(token);
      out.has_double = true;
    } else {
      out.d = 0.0;
      out.has_double = false;
    }
  };

  if (!tok.fits_int) {
    out.is_int = false;
    set_raw();
    set_double();
    return true;
  }

  out.is_int = true;
  out.i = tok.integer;
  out.clear_raw();
  out.has_double = false;
  return true;
}

// Up to 18 decimal digits always fit in int64_t, so short input tails
// can skip the general scanner. Validate the suffix here too so a lazy
// read-only parse never needs to scan the token again.
inline constexpr std::size_t max_short_number_bytes = 18;
enum class short_number_kind { invalid, integer, floating, inexact_fraction };

template<bool WholeRoot = false, bool CheckFraction = false>
#if defined(_MSC_VER)
__forceinline
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((always_inline)) inline
#else
inline
#endif
short_number_kind parse_short_number(const char* buf, std::size_t size, std::size_t& i,
                                     std::int64_t& out) noexcept {
  std::size_t p = i;
  if (p >= size || size - p > max_short_number_bytes) return short_number_kind::invalid;
  const bool neg = buf[p] == '-';
  p += static_cast<std::size_t>(neg);
  if (p == size || !is_digit(buf[p])) return short_number_kind::invalid;
  std::int64_t acc = static_cast<unsigned>(buf[p++] - '0');
  if (acc == 0) {
    if (p < size && is_digit(buf[p])) return short_number_kind::invalid;
  } else {
    if constexpr (WholeRoot) {
      if (size - p >= 7) {
        const auto word = swar_load(buf + p - 1);
        if (!swar_is_non_digit_fast(word)) {
          acc = static_cast<std::int64_t>(accumulate_eight_digits(word));
          p += 7;
        }
      }
    }
    while (p < size && is_digit(buf[p]))
      acc = acc * 10 + static_cast<unsigned>(buf[p++] - '0');
  }
  auto kind = short_number_kind::integer;
  if (p < size && buf[p] == '.') {
    kind = short_number_kind::floating;
    ++p;
    if (p == size || !is_digit(buf[p])) return short_number_kind::invalid;
    do { ++p; } while (p < size && is_digit(buf[p]));
  }
  if (p < size && (buf[p] == 'e' || buf[p] == 'E')) {
    kind = short_number_kind::floating;
    ++p;
    if (p == size) return short_number_kind::invalid;
    if (buf[p] == '+' || buf[p] == '-') ++p;
    if (p == size || !is_digit(buf[p])) return short_number_kind::invalid;
    do { ++p; } while (p < size && is_digit(buf[p]));
  } else if constexpr (CheckFraction) {
    // Without an exponent, an exact binary fraction must cancel every
    // factor of five in its denominator. Inspect the last digit already read.
    if (kind == short_number_kind::floating && buf[p - 1] != '0' && buf[p - 1] != '5')
      kind = short_number_kind::inexact_fraction;
  }
  out = neg ? -acc : acc;
  i = p;
  return kind;
}

// Keep numeric scratch state out of string/container parser frames. The
// compile-time policy removes floating conversion from the read-only variant.
template<bool ParseFp>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool parse_number_impl(const char* buf, std::size_t size, std::size_t& i,
                              number_value& out) {
  constexpr bool parse_fp = ParseFp;
  if (size - i > max_short_number_bytes) return parse_number_general(buf, size, i, out, parse_fp);
  const std::size_t start = i;
  const auto kind = parse_short_number(buf, size, i, out.i);
  if (kind == short_number_kind::invalid) return false;
  out.is_int = kind == short_number_kind::integer;
  if (!out.is_int && parse_fp) out.d = parse_double(buf + start, buf + i);
  return true;
}

// Keep numeric scratch state out of string/container parser frames. The
// compile-time policy removes floating conversion from the read-only variant.
template<bool ParseFp>
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool parse_number_impl(const char* buf, std::size_t size, std::size_t& i,
                              owned_number_value& out) {
  constexpr bool parse_fp = ParseFp;
  if (size - i > max_short_number_bytes) return parse_number_general(buf, size, i, out, parse_fp);
  const std::size_t start = i;
  const auto kind = parse_short_number(buf, size, i, out.i);
  if (kind == short_number_kind::invalid) return false;
  out.is_int = kind == short_number_kind::integer;
  if (out.is_int) {
    out.clear_raw();
    out.has_double = false;
  } else {
    out.set_raw(std::string_view(buf + start, i - start));
    out.d = parse_fp ? parse_double(buf + start, buf + i) : 0.0;
    out.has_double = parse_fp;
  }
  return true;
}

inline bool parse_number(const char* buf, std::size_t size, std::size_t& i,
                         number_value& out, bool parse_fp = true) {
  return parse_fp ? parse_number_impl<true>(buf, size, i, out)
                  : parse_number_impl<false>(buf, size, i, out);
}

inline bool parse_number(const char* buf, std::size_t size, std::size_t& i,
                         owned_number_value& out, bool parse_fp = true) {
  return parse_fp ? parse_number_impl<true>(buf, size, i, out)
                  : parse_number_impl<false>(buf, size, i, out);
}

inline bool parse_number(std::string_view s, std::size_t& i, number_value& out, bool parse_fp = true) {
  return parse_number(s.data(), s.size(), i, out, parse_fp);
}

inline bool parse_number(std::string_view s, std::size_t& i, owned_number_value& out, bool parse_fp = true) {
  return parse_number(s.data(), s.size(), i, out, parse_fp);
}

inline bool is_literal_start(char c) noexcept {
  return c == 't' || c == 'f' || c == 'n';
}

} // namespace detail

class value;

namespace detail {

inline std::string_view legacy_number_token(const value& v) noexcept;

} // namespace detail

class value {
public:
  using array = std::vector<value>;
  using object = std::vector<std::pair<std::string, value>>;

  enum class kind { null, boolean, number, string, array, object };

  value() noexcept : data_(std::monostate{}) {}
  value(std::nullptr_t) noexcept : data_(std::monostate{}) {}
  value(bool b) : data_(b) {}

  static value integer(std::int64_t i) {
    detail::owned_number_value n;
    n.is_int = true;
    n.i = i;
    n.has_double = false;
    n.d = 0.0;
    n.clear_raw();
    value v;
    v.data_ = n;
    return v;
  }

  static value number(double d) {
    detail::owned_number_value n;
    n.is_int = false;
    n.has_double = true;
    n.d = d;
    n.clear_raw();
    value v;
    v.data_ = n;
    return v;
  }

  value(std::string s) : data_(std::move(s)) {}
  value(const char* s) : data_(std::string(s)) {}
  value(array a) : data_(std::move(a)) {}
  value(object o) : data_(std::move(o)) {}

  kind type() const noexcept {
    switch (data_.index()) {
      case 0: return kind::null;
      case 1: return kind::boolean;
      case 2: return kind::number;
      case 3: return kind::string;
      case 4: return kind::array;
      case 5: return kind::object;
      default: return kind::null;
    }
  }

  bool is_null() const noexcept { return std::holds_alternative<std::monostate>(data_); }
  bool is_bool() const noexcept { return std::holds_alternative<bool>(data_); }
  bool is_number() const noexcept { return std::holds_alternative<detail::owned_number_value>(data_); }
  bool is_string() const noexcept { return std::holds_alternative<std::string>(data_); }
  bool is_array() const noexcept { return std::holds_alternative<array>(data_); }
  bool is_object() const noexcept { return std::holds_alternative<object>(data_); }

  bool as_bool() const { return std::get<bool>(data_); }

  bool is_int() const noexcept {
    if (!is_number()) return false;
    return std::get<detail::owned_number_value>(data_).is_int;
  }

  std::int64_t as_int() const {
    const auto& n = std::get<detail::owned_number_value>(data_);
    if (!n.is_int) throw std::runtime_error("chjson: number is not int");
    return n.i;
  }

  double as_double() const {
    const auto& n = std::get<detail::owned_number_value>(data_);
    if (n.is_int) return static_cast<double>(n.i);
    const auto tok = n.raw_token();
    if (!tok.empty()) {
      if (!n.has_double) {
        n.d = detail::parse_double(tok);
        n.has_double = true;
      }
      return n.d;
    }
    return n.d;
  }

  const std::string& as_string() const { return std::get<std::string>(data_); }
  const array& as_array() const { return std::get<array>(data_); }
  const object& as_object() const { return std::get<object>(data_); }

  array& as_array() { return std::get<array>(data_); }
  object& as_object() { return std::get<object>(data_); }
  std::string& as_string() { return std::get<std::string>(data_); }

  const value* find(std::string_view key) const noexcept {
    if (!is_object()) return nullptr;
    const auto& o = std::get<object>(data_);
    for (const auto& kv : o) {
      if (kv.first == key) return &kv.second;
    }
    return nullptr;
  }

  value* find(std::string_view key) noexcept {
    if (!is_object()) return nullptr;
    auto& o = std::get<object>(data_);
    for (auto& kv : o) {
      if (kv.first == key) return &kv.second;
    }
    return nullptr;
  }

private:
  // index: 0 null, 1 bool, 2 number, 3 string, 4 array, 5 object
  std::variant<std::monostate, bool, detail::owned_number_value, std::string, array, object> data_;

  friend struct parser;
  friend void dump_to(std::string&, const value&, bool, int);
  friend std::string_view detail::legacy_number_token(const value&) noexcept;
};

struct parse_options {
  std::size_t max_depth{256};
  bool require_eof{true};
};

// Options for opt-in multithreaded dumping.
//
// Notes:
// - Multithreaded dumping is primarily beneficial for very large arrays/objects.
// - For small values it may be slower due to task overhead.
struct dump_mt_options {
  bool pretty{false};
  // 0 => use std::thread::hardware_concurrency() (clamped to >= 1)
  unsigned max_threads{0};
  // Only parallelize arrays/objects with at least this many items.
  std::size_t min_parallel_items{1024};
  // Limit parallelization depth to avoid task explosion.
  unsigned max_parallel_depth{1};
};

// Forward declaration: forced-mt dump() wrappers call this.
inline void dump_to_mt(std::string& out, const value& v, dump_mt_options opt);

// Options for parallel parsing of many independent JSON texts.
struct parse_many_options {
  parse_options opt{};
  // 0 => use std::thread::hardware_concurrency() (clamped to >= 1)
  unsigned max_threads{0};
};

// Legacy: fully owning DOM value tree (std::string/std::vector backed).
// Kept for programmatic construction + deep-copy parsing when desired.
struct value_parse_result {
  value val;
  error err;
};

namespace detail {

// The width excludes both quotes. A final partial word can overlap an
// already checked word, but never reads outside the string.
inline bool plain_ascii_span(const char* p, std::size_t width) noexcept {
  if (width < 8) {
    for (std::size_t i = 0; i < width; ++i)
      if (string_special_bytes[static_cast<unsigned char>(p[i])]) return false;
    return true;
  }
  std::size_t i = 0;
  while (width - i >= 32) {
    if (!plain_string_block<32, true>(p + i)) return false;
    i += 32;
  }
  while (width - i >= 8) {
    if (swar_is_string_special_fast(swar_load(p + i))) return false;
    i += 8;
  }
  return i == width || !swar_is_string_special_fast(swar_load(p + width - 8));
}

struct fixed_string_layout {
  std::size_t count = 0;
  std::size_t width = 0;
};

// Inspect a compact root with equal-width plain ASCII string values.
// Keys may have different widths. Validate every byte before allocating,
// leaving the input, cursor and diagnostics untouched on a failed probe.
template<bool Object>
inline fixed_string_layout inspect_fixed_strings(std::string_view s) noexcept {
  if (s.size() < 1024 || s[0] != (Object ? '{' : '[') || s[1] != '"' ||
      s.back() != (Object ? '}' : ']') || s[s.size() - 2] != '"') return {};
  constexpr std::size_t max_key = 31, max_value = 128;
  const char* buf = s.data();
  const std::size_t size = s.size();
  std::size_t pos = 1, count = 0, width = 0;
  while (true) {
    if constexpr (Object) {
      const auto limit = pos + (std::min)(size - pos, max_key + 2);
      const auto end = scan_string_special(buf, limit, pos + 1);
      if (end == limit || size - end < 3 || buf[end] != '"' ||
          buf[end + 1] != ':' || buf[end + 2] != '"') return {};
      pos = end + 2;
    }
    const auto begin = pos + 1;
    if (!count) {
      const auto limit = begin + (std::min)(size - begin, max_value + 1);
      const auto stop = scan_string_special(buf, limit, begin);
      if (stop == limit || buf[stop] != '"') return {};
      width = stop - begin;
      if (buf[size - width - 3] != '"') return {};
      if constexpr (!Object) {
        if ((size - 1) % (width + 3)) return {};
      }
    }
    if (size - begin < width + 2) return {};
    const auto end = begin + width;
    if (buf[end] != '"') return {};
    if (count && !plain_ascii_span(buf + begin, width)) return {};
    ++count;
    // Avoid validating a long prefix twice when escapes occur near the end.
    if (count == 2 && std::memchr(buf + end, '\\', size - end)) return {};
    pos = end + 2;
    if (pos == size) break;
    if (buf[end + 1] != ',' || buf[pos] != '"') return {};
  }
  return {count, width};
}

// Quotes were validated above. Recover each key length without storing
// a separate table of offsets.
inline std::size_t validated_key_length(const char* p, const char* end) noexcept {
  if (end - p >= 8) {
    const auto mask = swar_eq_fast(swar_load(p), '"');
    if (mask) return swar_first_byte(mask);
    if (end - p >= 16) {
      const auto next = swar_eq_fast(swar_load(p + 8), '"');
      if (next) return 8 + swar_first_byte(next);
    }
  }
  return static_cast<std::size_t>(static_cast<const char*>(std::memchr(p, '"', end - p)) - p);
}

template<bool Object, class Emit>
inline void visit_fixed_strings(std::string_view s, const fixed_string_layout layout, Emit emit) {
  const char* p = s.data() + 2;
  const char* end = s.data() + s.size();
  for (std::size_t k = 0; k < layout.count; ++k) {
    std::string_view name;
    if constexpr (Object) {
      const auto n = validated_key_length(p, end);
      name = std::string_view(p, n);
      p += n + 3;
    }
    const auto n = layout.width;
    emit(name, std::string_view(p, n));
    if (k + 1 < layout.count) p += n + 3;
  }
}

} // namespace detail

struct parser {
  std::string_view s;
  std::size_t i{0};
  parse_options opt;

  value_parse_result run() {
    value_parse_result r;
    detail::skip_ws(s, i);
    r.val = parse_value(0, r.err);
    if (r.err) return r;

    detail::skip_ws(s, i);
    if (opt.require_eof && i != s.size()) {
      set_error(r.err, error_code::trailing_characters);
      return r;
    }
    return r;
  }

  void set_error(error& e, error_code code, std::size_t at = std::numeric_limits<std::size_t>::max()) {
    if (e) return;
    e.code = code;
    e.offset = (at == std::numeric_limits<std::size_t>::max()) ? i : at;
    detail::update_line_col(s, e.offset, e.line, e.column);
  }

  value parse_value(std::size_t depth, error& e) {
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep);
      return nullptr;
    }
    if (i >= s.size()) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }

    const char c = s[i];
    switch (c) {
      case 'n': return parse_literal("null", 4, nullptr, e);
      case 't': return parse_literal("true", 4, value(true), e);
      case 'f': return parse_literal("false", 5, value(false), e);
      case '"': {
        std::string out;
        if (!parse_string(out, e)) return nullptr;
        return value(std::move(out));
      }
      case '[': return parse_array(depth + 1, e);
      case '{': return parse_object(depth + 1, e);
      default: {
        if (c == '-' || (c >= '0' && c <= '9')) {
          detail::owned_number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(s, i, num, /*parse_fp=*/false)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          value v;
          v.data_ = std::move(num);
          return v;
        }
        set_error(e, error_code::invalid_value);
        return nullptr;
      }
    }
  }

  value parse_literal(const char* lit, std::size_t len, value v, error& e) {
    if (i + len > s.size()) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }
    if (std::memcmp(s.data() + i, lit, len) != 0) {
      set_error(e, error_code::invalid_value);
      return nullptr;
    }
    i += len;
    return v;
  }

  bool parse_string(std::string& out, error& e) {
    // JSON string: " ... ", disallow raw control chars.
    if (i >= s.size() || s[i] != '"') {
      set_error(e, error_code::invalid_string);
      return false;
    }
    const std::size_t quote_pos = i;
    ++i;
    out.clear();

    const char* base = s.data();
    const std::size_t n = s.size();
    std::size_t chunk_begin = i;

    while (i < n) {
      i = detail::scan_string_special(base, n, i);
      if (i >= n) break;
      const unsigned char uc = static_cast<unsigned char>(base[i]);
      const char c = base[i];

      if (c == '"') {
        if (i > chunk_begin) out.append(base + chunk_begin, i - chunk_begin);
        ++i;
        return true;
      }

      if (c == '\\') {
        if (i > chunk_begin) out.append(base + chunk_begin, i - chunk_begin);
        ++i;
        if (i >= n) {
          set_error(e, error_code::unexpected_eof, quote_pos);
          return false;
        }
        const char esc = base[i++];
        switch (esc) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            std::uint32_t cp = 0;
            if (!detail::parse_u4(s, i, cp)) {
              set_error(e, error_code::invalid_unicode_escape, i);
              return false;
            }
            if (cp >= 0xD800u && cp <= 0xDBFFu) {
              if (i + 2 > n || base[i] != '\\' || base[i + 1] != 'u') {
                set_error(e, error_code::invalid_utf16_surrogate, i);
                return false;
              }
              i += 2;
              std::uint32_t low = 0;
              if (!detail::parse_u4(s, i, low)) {
                set_error(e, error_code::invalid_unicode_escape, i);
                return false;
              }
              if (low < 0xDC00u || low > 0xDFFFu) {
                set_error(e, error_code::invalid_utf16_surrogate, i);
                return false;
              }
              const std::uint32_t hi = cp - 0xD800u;
              const std::uint32_t lo = low - 0xDC00u;
              cp = 0x10000u + ((hi << 10) | lo);
            } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
              set_error(e, error_code::invalid_utf16_surrogate, i);
              return false;
            }
            detail::append_utf8(out, cp);
            break;
          }
          default:
            set_error(e, error_code::invalid_escape, i - 1);
            return false;
        }
        chunk_begin = i;
        continue;
      }

      if (uc <= 0x1F) {
        set_error(e, error_code::invalid_string, i);
        return false;
      }

      if (uc >= 0x80) {
        if (!detail::consume_utf8_run(base, n, i)) {
          set_error(e, error_code::invalid_string, i);
          return false;
        }
      } else {
        ++i;
      }
    }

    set_error(e, error_code::unexpected_eof, quote_pos);
    return false;
  }

private:
  struct primitive_run {
    std::size_t count{0};
    std::size_t end{0};
    bool complete{false};
  };

  // Remember only validated elements with a delimiter. A late nested
  // value or error can then resume at the first uncommitted token.
  primitive_run inspect_primitives(std::size_t pos) const noexcept {
    primitive_run run;
    while (pos < s.size()) {
      const char first = s[pos];
      if (first == '-' || detail::is_digit(first)) {
        if (first == '-') ++pos;
        if (pos == s.size() || !detail::is_digit(s[pos])) break;
        pos = s[pos] == '0' ? pos + 1 : detail::scan_digits(s.data(), s.size(), pos);
        if (pos < s.size() && (s[pos] == '.' || s[pos] == 'e' || s[pos] == 'E')) {
          detail::number_scan_result suffix;
          detail::scan_float_suffix(s.data(), s.size(), pos, suffix);
          if (!suffix.ok) break;
          pos = suffix.end;
        }
      } else if ((first == 't' && s.substr(pos, 4) == "true") ||
                 (first == 'n' && s.substr(pos, 4) == "null")) {
        pos += 4;
      } else if (first == 'f' && s.substr(pos, 5) == "false") {
        pos += 5;
      } else {
        break;
      }
      detail::skip_ws(s, pos);
      if (pos == s.size() || (s[pos] != ',' && s[pos] != ']')) break;
      ++run.count;
      run.end = pos + 1;
      if (s[pos] == ']') {
        run.complete = true;
        break;
      }
      ++pos;
      detail::skip_ws(s, pos);
    }
    return run;
  }

  // Build directly in the vector, keeping the original spelling for lazy
  // numbers. The final separator and any preceding whitespace are known.
  void append_primitives(value::array& elements, const primitive_run& run) {
    for (std::size_t index = 0; index < run.count; ++index) {
      const char first = s[i];
      if (first == '-' || detail::is_digit(first)) {
        const auto token = detail::scan_number_token(s.data(), s.size(), i);
        auto& number = elements.emplace_back().data_.emplace<detail::owned_number_value>();
        number.is_int = token.fits_int;
        if (token.fits_int) number.i = token.integer;
        else number.set_raw(s.substr(i, token.end - i));
        i = token.end;
      } else if (first == 'n') {
        elements.emplace_back(nullptr);
        i += 4;
      } else {
        elements.emplace_back(first == 't');
        i += first == 't' ? 4 : 5;
      }
      if (index + 1 == run.count) break;
      detail::skip_ws(s, i);
      ++i;
      detail::skip_ws(s, i);
    }
    i = run.end;
  }

  // Only a closing quote can end a plain ASCII string. Remember the
  // common width when possible, without allocating a table of offsets.
  primitive_run inspect_plain_strings(std::size_t pos, std::size_t& width) const noexcept {
    primitive_run run;
    while (pos < s.size() && s[pos] == '"') {
      const auto start = pos + 1;
      const auto end = detail::scan_string_special(s.data(), s.size(), start);
      if (end == s.size() || s[end] != '"') break;
      pos = end + 1;
      detail::skip_ws(s, pos);
      if (pos == s.size() || (s[pos] != ',' && s[pos] != ']')) break;
      if (!run.count) width = end - start;
      else if (width != end - start) width = std::string_view::npos;
      ++run.count;
      run.end = pos + 1;
      if (s[pos++] == ']') {
        run.complete = true;
        break;
      }
      detail::skip_ws(s, pos);
    }
    return run;
  }

  void append_plain_strings(value::array& elements, const primitive_run& run, std::size_t width) {
    for (std::size_t k = 0; k < run.count; ++k) {
      ++i;
      const char* start = s.data() + i;
      auto length = width;
      if (length == std::string_view::npos) {
        // The sizing pass validated all quotes, separators and control bytes.
        const auto* end = static_cast<const char*>(std::memchr(start, '"', run.end - i));
        length = static_cast<std::size_t>(end - start);
      }
      elements.emplace_back().data_.emplace<std::string>(start, length);
      if (k + 1 == run.count) break;
      i += length + 1;
      detail::skip_ws(s, i);
      ++i;
      detail::skip_ws(s, i);
    }
    i = run.end;
  }

public:
  value parse_array(std::size_t depth, error& e) {
    assert(i < s.size() && s[i] == '[');
    ++i;
    detail::skip_ws(s, i);

    value::array a;
    if (i < s.size() && s[i] == ']') {
      ++i;
      return value(std::move(a));
    }
    if (depth == 1 && s.size() - i >= 1024 && depth < opt.max_depth) {
      const char first = s[i];
      if (first == '"' && i == 1) {
        const auto layout = detail::inspect_fixed_strings<false>(s);
        if (layout.count && layout.count <= a.max_size()) {
          a.reserve(layout.count);
          detail::visit_fixed_strings<false>(s, layout, [&](std::string_view, std::string_view text) {
            a.emplace_back().data_.emplace<std::string>(text);
          });
          i = s.size();
          return value(std::move(a));
        }
      }
      primitive_run run;
      std::size_t width = 0;
      // When the reserve estimate would hit its cap, a long first
      // string makes a second input pass more costly than vector growth.
      // Let the ordinary parser copy these strings as it scans them.
      constexpr std::size_t probe = 2048;
      constexpr std::size_t reserve_limit = 4096;
      const bool large_strings = first == '"' && s.size() - i >= 72u * reserve_limit &&
          detail::scan_string_special(s.data(), i + 1 + probe, i + 1) == i + 1 + probe;
      if (first == '"' && !large_strings) run = inspect_plain_strings(i, width);
      else if (first == '-' || detail::is_digit(first) || detail::is_literal_start(first))
        run = inspect_primitives(i);
      if (run.complete && run.count <= a.max_size()) {
        a.reserve(run.count);
      } else if (large_strings) {
        // Use geometric steps so later vector growth stays on the same
        // capacity sequence as the usual power-of-two reserve limit.
        std::size_t slots = 128;
        while (slots < reserve_limit && slots * probe < (s.size() - i) / 2) slots *= 2;
        a.reserve(slots);
      } else if (s.size() - i >= 8192) {
        // Keep the bounded estimate when the final array size is unknown.
        a.reserve((std::min)((s.size() - i) / 72, reserve_limit));
      }
      if (run.count) {
        if (first == '"') append_plain_strings(a, run, width);
        else append_primitives(a, run);
        if (run.complete) return value(std::move(a));
      }
    }

    while (true) {
      detail::skip_ws(s, i);
      value elem = parse_value(depth, e);
      if (e) return nullptr;
      a.emplace_back(std::move(elem));

      detail::skip_ws(s, i);
      if (i >= s.size()) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      const char c = s[i++];
      if (c == ',') {
        continue;
      }
      if (c == ']') {
        return value(std::move(a));
      }
      set_error(e, error_code::expected_comma_or_end, i - 1);
      return nullptr;
    }
  }

  value parse_object(std::size_t depth, error& e) {
    assert(i < s.size() && s[i] == '{');
    ++i;
    detail::skip_ws(s, i);

    value::object o;
    if (i < s.size() && s[i] == '}') {
      ++i;
      return value(std::move(o));
    }
    if (depth == 1 && i == 1 && opt.max_depth > 1 && s.size() >= 1024) {
      const auto layout = detail::inspect_fixed_strings<true>(s);
      if (layout.count && layout.count <= o.max_size()) {
        o.reserve(layout.count);
        detail::visit_fixed_strings<true>(s, layout, [&](std::string_view key, std::string_view text) {
          auto& member = o.emplace_back();
          member.first.assign(key.data(), key.size());
          member.second.data_.emplace<std::string>(text);
        });
        i = s.size();
        return value(std::move(o));
      }
    }
    // Four slots cover most small objects.
    o.reserve(4);

    while (true) {
      detail::skip_ws(s, i);
      if (i >= s.size()) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      if (s[i] != '"') {
        set_error(e, error_code::expected_key_string);
        return nullptr;
      }
      std::string key;
      if (!parse_string(key, e)) return nullptr;

      detail::skip_ws(s, i);
      if (i >= s.size()) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      if (s[i] != ':') {
        set_error(e, error_code::expected_colon);
        return nullptr;
      }
      ++i;

      detail::skip_ws(s, i);
      value v = parse_value(depth, e);
      if (e) return nullptr;
      o.emplace_back(std::move(key), std::move(v));

      detail::skip_ws(s, i);
      if (i >= s.size()) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      const char c = s[i++];
      if (c == ',') continue;
      if (c == '}') return value(std::move(o));
      set_error(e, error_code::expected_comma_or_end, i - 1);
      return nullptr;
    }
  }
};

inline value_parse_result parse_value(std::string_view json, parse_options opt = {}) try {
  parser p;
  p.s = json;
  p.opt = opt;
  return p.run();
} catch (const std::bad_alloc&) {
  return {value(nullptr), {error_code::out_of_memory}};
}

inline value parse_value_or_throw(std::string_view json, parse_options opt = {}) {
  auto r = parse_value(json, opt);
  if (r.err) throw std::runtime_error("chjson: parse failed");
  return std::move(r.val);
}

namespace detail {
// Shared predicate: does this word contain a byte that must be escaped when
// serialized, i.e. '"', '\\', or any control byte <= 0x1F?
inline std::uint64_t swar_needs_escape_mask(std::uint64_t v) noexcept {
  return swar_needs_escape_fast(v);
}

inline bool needs_escaping(std::string_view s) noexcept {
  const char* p = s.data();
  const std::size_t n = s.size();

  std::size_t i = 0;
  // Portable SWAR scan (eight bytes per iteration on every architecture).
  while (i + 8 <= n) {
    if (swar_needs_escape_mask(swar_load(p + i)) != 0ull) return true;
    i += 8;
  }
  for (; i < n; ++i) {
    const unsigned char uc = static_cast<unsigned char>(p[i]);
    const char c = p[i];
    if (c == '"' || c == '\\' || uc <= 0x1F) return true;
  }
  return false;
}

inline std::size_t find_first_escape(std::string_view s) noexcept {
  const char* p = s.data();
  const std::size_t n = s.size();

  // Very small strings are common in object keys; avoid word-scan setup overhead.
  if (n < 8) {
    for (std::size_t i = 0; i < n; ++i) {
      const unsigned char uc = static_cast<unsigned char>(p[i]);
      const char c = p[i];
      if (c == '"' || c == '\\' || uc <= 0x1F) return i;
    }
    return n;
  }

  std::size_t i = 0;
  while (n - i >= 64 && plain_string_block<64, false>(p + i)) i += 64;
  // If the preceding blocks were clean, a final overlapping block
  // covers a long tail without a series of individual word checks.
  if (i && n - i >= 16 && n - i < 64 && plain_string_block<64, false>(p + n - 64)) return n;
  while (i + 8 <= n) {
    const std::uint64_t m = swar_needs_escape_mask(swar_load(p + i));
    if (m != 0ull) return i + swar_first_byte(m);
    i += 8;
  }
  for (; i < n; ++i) {
    const unsigned char uc = static_cast<unsigned char>(p[i]);
    const char c = p[i];
    if (c == '"' || c == '\\' || uc <= 0x1F) return i;
  }
  return n;
}

inline constexpr auto encoded_escape = [] {
  std::array<char, 256> table{};
  table['"'] = '"'; table['\\'] = '\\';
  table['\b'] = 'b'; table['\f'] = 'f'; table['\n'] = 'n';
  table['\r'] = 'r'; table['\t'] = 't';
  return table;
}();

inline std::size_t write_escape(char* dst, unsigned char byte, char esc) noexcept {
  if (esc) {
    dst[0] = '\\';
    dst[1] = esc;
    return 2;
  }
  static constexpr char hex[] = "0123456789ABCDEF";
  std::memcpy(dst, "\\u00", 4);
  dst[4] = hex[byte >> 4];
  dst[5] = hex[byte & 0xF];
  return 6;
}

// Batch adjacent escapes into a bounded local buffer. Sparse strings still copy
// their ordinary spans directly, while dense strings avoid one append per byte.
inline void dump_escape_content(std::string& out, std::string_view s) {
  const char* data = s.data();
  const std::size_t n = s.size();
  char escaped[256];
  std::size_t used = 0;
  for (std::size_t i = 0; i < n;) {
    const unsigned char uc = static_cast<unsigned char>(data[i]);
    const char esc = encoded_escape[uc];
    if (used > sizeof(escaped) - 6) {
      out.append(escaped, used);
      used = 0;
    }
    if (esc || uc < 0x20) {
      used += write_escape(escaped + used, uc, esc);
    } else {
      out.append(escaped, used);
      used = 0;
      const auto count = find_first_escape(s.substr(i));
      out.append(data + i, count);
      i += count;
      continue;
    }
    ++i;
  }
  out.append(escaped, used);
}

template<bool Key>
inline std::size_t write_short_quoted(char* quoted, std::string_view s) noexcept {
  std::size_t used = 1;
  quoted[0] = '"';
  for (char c : s) {
    const auto uc = static_cast<unsigned char>(c);
    const auto esc = encoded_escape[uc];
    if (esc || uc < 0x20) {
      used += write_escape(quoted + used, uc, esc);
    } else {
      quoted[used++] = c;
    }
  }
  quoted[used++] = '"';
  if constexpr (Key) quoted[used++] = ':';
  return used;
}

template<bool Key>
inline void dump_quoted(std::string& out, std::string_view s) {
  const char* data = s.data();
  const std::size_t n = s.size();
  // Quote short keys and values in one append, including any escapes.
  if (n <= 16) {
    char quoted[2 + 16 * 6 + Key]; // A control byte can expand to six characters.
    const auto used = write_short_quoted<Key>(quoted, s);
    out.append(quoted, used);
    return;
  }

  const std::size_t first = find_first_escape(s);
  if (first == n && n <= 32) {
    char quoted[2 + 32 + Key];
    quoted[0] = '"';
    // The two in-bounds copies overlap for lengths between 17 and 31.
    std::memcpy(quoted + 1, data, 16);
    std::memcpy(quoted + 1 + n - 16, data + n - 16, 16);
    quoted[n + 1] = '"';
    if constexpr (Key) quoted[n + 2] = ':';
    out.append(quoted, n + 2 + Key);
    return;
  }
  out.push_back('"');
  if (first == n) {
    out.append(data, n);
    if constexpr (Key) out.append("\":", 2);
    else out.push_back('"');
    return;
  }

  if (first > 0) out.append(data, first);
  dump_escape_content(out, s.substr(first));
  if constexpr (Key) out.append("\":", 2);
  else out.push_back('"');
}

inline void dump_escaped(std::string& out, std::string_view s) {
  dump_quoted<false>(out, s);
}

inline constexpr auto digit_pairs = [] {
  std::array<char, 200> pairs{};
  for (unsigned i = 0; i < 100; ++i) {
    pairs[2 * i] = static_cast<char>('0' + i / 10);
    pairs[2 * i + 1] = static_cast<char>('0' + i % 10);
  }
  return pairs;
}();

// Write the leading one to four decimal digits, without zero padding.
inline char* write_leading_digits(char* dst, unsigned value) noexcept {
  if (value < 100) {
    if (value < 10) {
      *dst++ = static_cast<char>('0' + value);
      return dst;
    }
    std::memcpy(dst, digit_pairs.data() + 2 * value, 2);
    return dst + 2;
  }
  const auto high = value / 100;
  if (high < 10) *dst++ = static_cast<char>('0' + high);
  else {
    std::memcpy(dst, digit_pairs.data() + 2 * high, 2);
    dst += 2;
  }
  std::memcpy(dst, digit_pairs.data() + 2 * (value % 100), 2);
  return dst + 2;
}

inline void write_four_digits(char* dst, unsigned n) noexcept {
  std::memcpy(dst, digit_pairs.data() + 2 * (n / 100), 2);
  std::memcpy(dst + 2, digit_pairs.data() + 2 * (n % 100), 2);
}

inline char* write_short_unsigned(char* dst, unsigned n) noexcept {
  if (n < 10000) return write_leading_digits(dst, n);
  dst = write_leading_digits(dst, n / 10000);
  write_four_digits(dst, n % 10000);
  return dst + 4;
}

inline void write_eight_digits(char* dst, unsigned n) noexcept {
  write_four_digits(dst, n / 10000);
  write_four_digits(dst + 4, n % 10000);
}

// The caller provides 20 bytes, including room for the sign of INT64_MIN.
inline char* write_array_integer(char* dst, std::int64_t value) noexcept {
  auto n = static_cast<std::uint64_t>(value);
  if (value < 0) {
    *dst++ = '-';
    n = 0 - n;
  }
  constexpr std::uint64_t group = 100000000;
  if (n < group) return write_short_unsigned(dst, static_cast<unsigned>(n));
  const auto high = n / group;
  if (high < group) dst = write_short_unsigned(dst, static_cast<unsigned>(high));
  else {
    dst = write_leading_digits(dst, static_cast<unsigned>(high / group));
    write_eight_digits(dst, static_cast<unsigned>(high % group));
    dst += 8;
  }
  write_eight_digits(dst, static_cast<unsigned>(n % group));
  return dst + 8;
}

inline void dump_int64(std::string& out, std::int64_t v) {
  if (static_cast<std::uint64_t>(v) < 10) {
    out.push_back(static_cast<char>('0' + v));
    return;
  }
  // Fill from the end, avoiding a separate pass to determine decimal length.
  char buf[20]; // sign plus up to 19 digits (including INT64_MIN)
  char* end = buf + sizeof(buf);
  char* p = end;
  std::uint64_t n = static_cast<std::uint64_t>(v);
  if (v < 0) n = 0 - n;
  while (n >= 10000) {
    const auto chunk = static_cast<unsigned>(n % 10000);
    n /= 10000;
    p -= 4;
    std::memcpy(p, digit_pairs.data() + 2 * (chunk / 100), 2);
    std::memcpy(p + 2, digit_pairs.data() + 2 * (chunk % 100), 2);
  }
  unsigned head = static_cast<unsigned>(n);
  if (head >= 100) {
    p -= 2;
    std::memcpy(p, digit_pairs.data() + 2 * (head % 100), 2);
    head /= 100;
  }
  if (head < 10) {
    *--p = static_cast<char>('0' + head);
  } else {
    p -= 2;
    std::memcpy(p, digit_pairs.data() + 2 * head, 2);
  }
  if (v < 0) *--p = '-';
  out.append(p, static_cast<std::size_t>(end - p));
}

inline std::size_t integer_output_size(std::int64_t x) noexcept {
  auto magnitude = static_cast<std::uint64_t>(x);
  if (x < 0) magnitude = 0 - magnitude;
#if defined(__GNUC__) || defined(__clang__)
  // For 1..64 bits, floor(bits * 1233 / 4096) equals floor(bits * log10(2)).
  // A single comparison selects the smaller or larger possible digit count.
  static constexpr auto powers = [] {
    std::array<std::uint64_t, 20> p{};
    p[0] = 1;
    for (unsigned i = 1; i < p.size(); ++i) p[i] = p[i - 1] * 10;
    return p;
  }();
  // Zero needs one digit. Setting the low bit cannot cross a power of ten.
  magnitude |= 1u;
  const auto digits = ((64u - swar_clz64(magnitude)) * 1233u) >> 12;
  return (x < 0) + digits + (magnitude >= powers[digits]);
#else
  std::size_t digits = 1 + (x < 0);
  while (magnitude >= 10) {
    magnitude /= 10;
    ++digits;
  }
  return digits;
#endif
}

inline std::string_view legacy_number_token(const value& v) noexcept {
  return std::get<owned_number_value>(v.data_).raw_token();
}

template<class T>
inline std::string_view array_number_token(const T& item, bool pretty) noexcept {
  if constexpr (std::is_same_v<T, value>) {
    // The legacy pretty writer converts floating-point tokens.
    return pretty ? std::string_view{} : legacy_number_token(item);
  } else {
    const auto& num = item.u.num;
    return num.has_raw() ? std::string_view(num.raw_data, num.raw_size()) : std::string_view{};
  }
}

inline constexpr std::size_t k_short_array_string = 64;

template<class T>
inline std::string_view array_string(const T& v) {
  if constexpr (std::is_same_v<T, value>) return v.as_string();
  else return v.as_string_view();
}

// Count bytes for a flat root without converting raw numbers. Return zero
// if a token requires the general formatter or would exceed the reserve cap.
template<class T>
inline std::size_t primitive_array_size(const T* data, std::size_t n, bool pretty) noexcept {
  constexpr std::size_t limit = 16u * 1024u * 1024u;
  if (!n) return 2;
  // Charge one comma per item minus the first. Pretty roots also have a
  // final newline and a newline plus two spaces before each element.
  std::size_t total = pretty ? 2 : 1;
  for (std::size_t i = 0; i < n; ++i) {
    const auto& item = data[i];
    std::size_t bytes;
    if (item.is_number()) {
      bytes = item.is_int() ? integer_output_size(item.as_int()) : array_number_token(item, pretty).size();
      if (!bytes) return 0;
    } else if (item.is_bool()) bytes = item.as_bool() ? 4 : 5;
    else if (item.is_null()) bytes = 4;
    else if (item.is_string()) {
      const auto text = array_string(item);
      if (text.size() > k_short_array_string || needs_escaping(text)) return 0;
      bytes = text.size() + 2;
    } else return 0;
    if (bytes > limit) return 0;
    total += bytes + (pretty ? 4 : 1);
    if (total > limit) return 0;
  }
  return total;
}

// For dump_to, the opening bracket has already been emitted. Reused
// buffers that could fit the result skip the extra sizing pass.
template<class T>
inline bool reserve_array_output(std::string& out, const T* data, std::size_t n, bool pretty) {
  if (out.capacity() - out.size() >= n) return true;
  const auto size = primitive_array_size(data, n, pretty);
  if (!size || size - 1 > out.max_size() - out.size()) return false;
  out.reserve(out.size() + size - 1);
  return true;
}

inline std::size_t estimate_dump_reserve(const value& v, bool pretty);

inline std::size_t estimate_string_min(std::string_view s) {
  // Minimal estimate: quotes + raw bytes (does not account for escapes expanding).
  return 2 + s.size();
}

inline std::size_t estimate_dump_reserve(const value& v, bool pretty) {
  (void)pretty;
  switch (v.type()) {
    case value::kind::null: return 4;
    case value::kind::boolean: return 5;
    case value::kind::number: {
      return v.is_int() ? 24u : 32u;
    }
    case value::kind::string:
      return estimate_string_min(v.as_string());
    case value::kind::array: {
      const auto& a = v.as_array();
      std::size_t sum = 2; // [ ]
      if (!a.empty()) sum += (a.size() - 1); // commas
      for (const auto& e : a) sum += estimate_dump_reserve(e, pretty);
      return sum;
    }
    case value::kind::object: {
      const auto& o = v.as_object();
      std::size_t sum = 2; // { }
      if (!o.empty()) sum += (o.size() - 1); // commas
      for (const auto& kv : o) {
        sum += estimate_string_min(kv.first);
        sum += 1; // ':'
        sum += estimate_dump_reserve(kv.second, pretty);
      }
      return sum;
    }
  }
  return 256;
}

inline void dump_double(std::string& out, double d) {
  if (!std::isfinite(d)) {
    throw std::runtime_error("chjson: cannot dump NaN/Inf as JSON number");
  }
  // Prefer std::to_chars: fast, locale-independent, allocation-free.
  // Use the shortest general representation first (typically the fastest),
  // and fall back to a max_digits10 round-trip path if needed.
  char buf[64];
  auto r = std::to_chars(buf, buf + sizeof(buf), d, std::chars_format::general);
  if (r.ec == std::errc{}) {
    out.append(buf, static_cast<std::size_t>(r.ptr - buf));
    return;
  }

  r = std::to_chars(buf, buf + sizeof(buf), d, std::chars_format::general,
                    std::numeric_limits<double>::max_digits10);
  if (r.ec == std::errc{}) {
    out.append(buf, static_cast<std::size_t>(r.ptr - buf));
    return;
  }

  // Fallback: should be rare (e.g., implementation limitations).
  const int n = std::snprintf(buf, sizeof(buf), "%.17g", d);
  if (n <= 0) throw std::runtime_error("chjson: failed to format double");
  if (static_cast<std::size_t>(n) < sizeof(buf)) {
    out.append(buf, static_cast<std::size_t>(n));
    return;
  }
  std::string tmp(static_cast<std::size_t>(n) + 1, '\0');
  std::snprintf(&tmp[0], tmp.size(), "%.17g", d);
  tmp.pop_back();
  out += tmp;
}

inline void dump_indent(std::string& out, int indent) {
  if (indent > 0) out.append(static_cast<std::size_t>(indent), ' ');
}

// Write the separator, newline and usual indentation with a single append.
inline void dump_line(std::string& out, bool comma, int indent) {
  static constexpr char prefix[] = ",\n                                ";
  constexpr int spaces = sizeof(prefix) - 3;
  const int width = (std::max)(0, (std::min)(indent, spaces));
  const unsigned start = comma ? 0 : 1;
  out.append(prefix + start, 2 - start + static_cast<unsigned>(width));
  if (indent > spaces) dump_indent(out, indent - spaces);
}

inline thread_local bool in_pool_worker = false;

inline unsigned effective_threads(unsigned max_threads) noexcept {
  if (in_pool_worker) return 1; // Nested parallel work must not wait on the same pool.
  if (max_threads == 0) {
    static const unsigned hc = []() noexcept {
      const unsigned v = std::thread::hardware_concurrency();
      return v == 0 ? 1u : v;
    }();
    return hc;
  }
  return max_threads;
}

class thread_pool {
public:
  explicit thread_pool(unsigned threads) {
    if (threads == 0) threads = 1;
    workers_.reserve(threads);
    try {
      for (unsigned i = 0; i < threads; ++i)
        workers_.emplace_back([this]() { worker_loop(); });
    } catch (...) {
      { std::lock_guard<std::mutex> lk(m_); stop_ = true; }
      cv_.notify_all();
      for (auto& worker : workers_) worker.join();
      throw;
    }
  }

  thread_pool(const thread_pool&) = delete;
  thread_pool& operator=(const thread_pool&) = delete;

  ~thread_pool() {
    {
      std::lock_guard<std::mutex> lk(m_);
      stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) {
      if (t.joinable()) t.join();
    }
  }

  template <class Fn>
  std::future<void> submit(Fn&& fn) {
    std::packaged_task<void()> task(std::forward<Fn>(fn));
    std::future<void> fut = task.get_future();
    {
      std::lock_guard<std::mutex> lk(m_);
      q_.emplace_back(std::move(task));
    }
    cv_.notify_one();
    return fut;
  }

private:
  void worker_loop() {
    in_pool_worker = true;
    for (;;) {
      std::packaged_task<void()> job;
      {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this]() { return stop_ || !q_.empty(); });
        if (stop_ && q_.empty()) return;
        job = std::move(q_.front());
        q_.pop_front();
      }
      job();
    }
  }

  std::mutex m_;
  std::condition_variable cv_;
  std::deque<std::packaged_task<void()>> q_;
  std::vector<std::thread> workers_;
  bool stop_{false};
};

inline thread_pool& mt_pool() {
  static thread_pool pool(effective_threads(0));
  return pool;
}

inline void maybe_reserve_small_aware(std::string& out, std::size_t cap) {
  // Avoid forcing heap allocation for tiny outputs (SSO).
  // For short strings / small objects and low iteration counts, an unconditional
  // reserve() dominates runtime and makes throughput look terrible.
  constexpr std::size_t k_sso_friendly_threshold = 32;
  if (cap > k_sso_friendly_threshold) out.reserve(cap);
}

} // namespace detail

namespace detail {

inline void dump_compact_iter(std::string& out, const value& root) {
  struct frame {
    const value* v;
    std::size_t idx;
  };
  // Non-recursive traversal. Keep the on-stack buffer <4KB to avoid __chkstk
  // probing overhead on Windows. Grow to heap only for very deep nesting.
  constexpr std::size_t k_small_cap = 240;
  frame small[k_small_cap];
  internal_array<frame> heap;
  frame* stack = small;
  std::size_t cap = k_small_cap;
  std::size_t sp = 0;
  stack[sp++] = frame{&root, 0};

  while (sp != 0) {
    frame& f = stack[sp - 1];
    const value& v = *f.v;

    switch (v.type()) {
      case value::kind::null:
        out.append("null", 4);
        --sp;
        break;
      case value::kind::boolean:
        if (v.as_bool()) out.append("true", 4);
        else out.append("false", 5);
        --sp;
        break;
      case value::kind::number:
        if (v.is_int()) dump_int64(out, v.as_int());
        else dump_double(out, v.as_double());
        --sp;
        break;
      case value::kind::string:
        dump_escaped(out, v.as_string());
        --sp;
        break;
      case value::kind::array: {
        const auto& a = v.as_array();
        if (f.idx == 0) {
          out.push_back('[');
          if (a.empty()) {
            out.push_back(']');
            --sp;
            break;
          }
        }
        if (f.idx == a.size()) {
          out.push_back(']');
          --sp;
          break;
        }
        if (f.idx > 0) out.push_back(',');
        const value* child = &a[f.idx++];
        if (sp == cap) {
          const std::size_t new_cap = cap * 2;
          auto grown = internal_array<frame>(new_cap);
          for (std::size_t j = 0; j < cap; ++j) grown[j] = stack[j];
          heap = std::move(grown);
          stack = heap.get();
          cap = new_cap;
        }
        stack[sp++] = frame{child, 0};
        break;
      }
      case value::kind::object: {
        const auto& o = v.as_object();
        if (f.idx == 0) {
          out.push_back('{');
          if (o.empty()) {
            out.push_back('}');
            --sp;
            break;
          }
        }
        if (f.idx == o.size()) {
          out.push_back('}');
          --sp;
          break;
        }
        if (f.idx > 0) out.push_back(',');
        const auto& kv = o[f.idx++];
        dump_quoted<true>(out, kv.first);
        if (sp == cap) {
          const std::size_t new_cap = cap * 2;
          auto grown = internal_array<frame>(new_cap);
          for (std::size_t j = 0; j < cap; ++j) grown[j] = stack[j];
          heap = std::move(grown);
          stack = heap.get();
          cap = new_cap;
        }
        stack[sp++] = frame{&kv.second, 0};
        break;
      }
    }
  }
}

// Leave long tokens and numbers requiring conversion to the ordinary
// formatter. The caller resumes at the first unconsumed element.
template<bool Pretty, class T>
inline std::size_t dump_number_prefix(std::string& out, const T* data, std::size_t n, bool chunk = false) {
  char buffer[512];
  char* cursor = buffer;
  std::size_t i = 0;
  if constexpr (!Pretty) {
    // Switch between runs of integers and unconverted number tokens.
    // An owned number may require the general formatter below.
    do {
      while (i < n && data[i].is_int()) {
        if (static_cast<std::size_t>(buffer + sizeof(buffer) - cursor) <= 20) {
          out.append(buffer, static_cast<std::size_t>(cursor - buffer));
          cursor = buffer;
        }
        if (i) *cursor++ = ',';
        if constexpr (std::is_same_v<T, value>) cursor = write_array_integer(cursor, data[i].as_int());
        else cursor = write_array_integer(cursor, data[i].u.num.int_value());
        ++i;
      }
      if constexpr (std::is_same_v<T, value>) {
        break;
      } else {
        while (i < n && data[i].is_number()) {
          const auto& num = data[i].u.num;
          const auto length = num.raw_size();
          if (num.is_int()) break;
          if (!num.has_raw() || length >= sizeof(buffer)) break;
          if (static_cast<std::size_t>(buffer + sizeof(buffer) - cursor) <= length) {
            out.append(buffer, static_cast<std::size_t>(cursor - buffer));
            cursor = buffer;
          }
          if (i) *cursor++ = ',';
          copy_token_bytes(cursor, num.raw_data, length);
          cursor += length;
          ++i;
        }
      }
    } while (i < n && data[i].is_int());
  }
  if constexpr (Pretty || std::is_same_v<T, value>) {
    for (; i < n && data[i].is_number(); ++i) {
      const bool integer = data[i].is_int();
      const auto token = integer ? std::string_view{} : array_number_token(data[i], Pretty);
      if (!integer && token.empty()) break;
      const auto length = integer ? 20u : token.size();
      constexpr std::size_t separator = Pretty ? 4 : 1;
      if (length > sizeof(buffer) - separator) break;
      const auto needed = length + separator;
      if (static_cast<std::size_t>(buffer + sizeof(buffer) - cursor) < needed) {
        out.append(buffer, static_cast<std::size_t>(cursor - buffer));
        cursor = buffer;
      }
      if (i) *cursor++ = ',';
      if constexpr (Pretty) {
        if (i || !chunk) *cursor++ = '\n';
        *cursor++ = ' ';
        *cursor++ = ' ';
      }
      if (integer) {
        if constexpr (std::is_same_v<T, value>) cursor = write_array_integer(cursor, data[i].as_int());
        else cursor = write_array_integer(cursor, data[i].u.num.int_value());
      } else {
        copy_token_bytes(cursor, token.data(), token.size());
        cursor += token.size();
      }
    }
  }
  if (i) out.append(buffer, static_cast<std::size_t>(cursor - buffer));
  return i;
}

template<bool Pretty = false, class T>
inline std::size_t dump_short_string_prefix(std::string& out, const T* data, std::size_t n, bool chunk = false) {
  char buffer[1024];
  char* cursor = buffer;
  std::size_t i = 0;
  for (; i < n && data[i].is_string(); ++i) {
    const auto text = array_string(data[i]);
    if (text.size() > k_short_array_string) break;
    const bool plain = !needs_escaping(text);
    if (!plain && text.size() > 16) break;
    const auto room = (plain ? text.size() : text.size() * 6) + (Pretty ? 6 : 3);
    if (static_cast<std::size_t>(buffer + sizeof(buffer) - cursor) < room) {
      out.append(buffer, static_cast<std::size_t>(cursor - buffer));
      cursor = buffer;
    }
    if (i) *cursor++ = ',';
    if constexpr (Pretty) {
      if (i || !chunk) *cursor++ = '\n';
      *cursor++ = ' ';
      *cursor++ = ' ';
    }
    if (plain) {
      *cursor++ = '"';
      if (!text.empty()) copy_token_bytes(cursor, text.data(), text.size());
      cursor += text.size();
      *cursor++ = '"';
    } else {
      cursor += write_short_quoted<false>(cursor, text);
    }
  }
  if (i) out.append(buffer, static_cast<std::size_t>(cursor - buffer));
  return i;
}

// Each batch starts with a separator. Omit the first comma of a
// serial run, or the comma and newline already supplied by a pretty chunk.
template<bool Pretty = false, class T>
inline std::size_t dump_literal_prefix(std::string& out, const T* data, std::size_t n,
                                       std::size_t skip = 1) {
  constexpr std::size_t batch = 96;
  constexpr std::size_t width = Pretty ? 9 : 6;
  char buffer[batch * width];
  std::size_t i = 0;
  while (i < n) {
    char* cursor = buffer;
    const auto end = i + (std::min)(n - i, batch);
    for (; i < end; ++i) {
      const auto& v = data[i];
      if (v.is_null()) {
        std::memcpy(cursor, Pretty ? ",\n  null" : ",null", width - 1);
        cursor += width - 1;
      } else if (v.is_bool()) {
        const bool b = v.as_bool();
        // Pretty tokens share an eight-byte store. Only false needs
        // the ninth byte. For true it is overwritten or left outside
        // the append, just like the compact token's terminator.
        const char* yes = Pretty ? ",\n  true" : ",true";
        const char* no = Pretty ? ",\n  false" : ",false";
        if constexpr (Pretty) {
          if (b) std::memcpy(cursor, yes, 8);
          else std::memcpy(cursor, no, 8);
          cursor[8] = 'e';
        } else std::memcpy(cursor, b ? yes : no, width);
        cursor += b ? width - 1 : width;
      } else break;
    }
    if (cursor != buffer) out.append(buffer + skip, static_cast<std::size_t>(cursor - buffer) - skip);
    if (i < end) break;
    skip = 0;
  }
  return i;
}

// The returned count excludes the separator before the next element.
template<class T>
inline std::size_t dump_compact_array_prefix(std::string& out, const T* data, std::size_t n) {
  if (n < 32) return 0;
  if (data[0].is_number() && data[1].is_number()) {
    return dump_number_prefix<false>(out, data, n);
  }
  if (data[0].is_null() || data[0].is_bool()) {
    if (!reserve_array_output(out, data, n, false)) return 0;
    return dump_literal_prefix(out, data, n);
  }
  if (data[0].is_string() && array_string(data[0]).size() <= k_short_array_string) {
    if (!reserve_array_output(out, data, n, false)) return 0;
    return dump_short_string_prefix(out, data, n);
  }
  return 0;
}

template<class T>
inline std::size_t dump_pretty_array_prefix(std::string& out, const T* data, std::size_t n,
                                            int indent, bool chunk = false, bool last = false) {
  if (indent != 0 || n < 32) return 0;
  if (!chunk && !reserve_array_output(out, data, n, true)) return 0;
  std::size_t written = 0;
  if (data[0].is_number()) written = dump_number_prefix<true>(out, data, n, chunk);
  else if (data[0].is_null() || data[0].is_bool()) written = dump_literal_prefix<true>(out, data, n, chunk ? 2 : 1);
  else if (data[0].is_string()) written = dump_short_string_prefix<true>(out, data, n, chunk);
  if (chunk && written) {
    if (written < n || !last) out.push_back(',');
    out.push_back('\n');
  }
  return written;
}

} // namespace detail

inline void dump_to_compact(std::string& out, const value& v);

inline void dump_to_pretty(std::string& out, const value& v, int indent) {
  switch (v.type()) {
    case value::kind::null:
      out.append("null", 4);
      return;
    case value::kind::boolean:
      if (v.as_bool()) out.append("true", 4);
      else out.append("false", 5);
      return;
    case value::kind::number: {
      if (v.is_int()) detail::dump_int64(out, v.as_int());
      else detail::dump_double(out, v.as_double());
      return;
    }
    case value::kind::string:
      detail::dump_escaped(out, v.as_string());
      return;
    case value::kind::array: {
      const auto& a = v.as_array();
      out.push_back('[');
      const auto first = detail::dump_pretty_array_prefix(out, a.data(), a.size(), indent);
      for (std::size_t idx = first; idx < a.size(); ++idx) {
        detail::dump_line(out, idx != 0, indent + 2);
        dump_to_pretty(out, a[idx], indent + 2);
      }
      if (!a.empty()) detail::dump_line(out, false, indent);
      out.push_back(']');
      return;
    }
    case value::kind::object: {
      const auto& o = v.as_object();
      out.push_back('{');
      for (std::size_t idx = 0; idx < o.size(); ++idx) {
        detail::dump_line(out, idx != 0, indent + 2);
        detail::dump_escaped(out, o[idx].first);
        out.append(": ", 2);
        dump_to_pretty(out, o[idx].second, indent + 2);
      }
      if (!o.empty()) detail::dump_line(out, false, indent);
      out.push_back('}');
      return;
    }
  }
}

inline void dump_to_compact(std::string& out, const value& v) {
  dump_to(out, v, /*pretty=*/false, 0);
}

inline void dump_to(std::string& out, const value& v, bool pretty = false, int indent = 0) {
  if (!pretty) {
    struct frame {
      const value* v;
      std::size_t idx;
    };
    // Keep the on-stack buffer <4KB to avoid __chkstk probing overhead on Windows.
    // Grow to heap only for very deep nesting.
    constexpr std::size_t k_small_cap = 240;
    frame small[k_small_cap];
    detail::internal_array<frame> heap;
    frame* stack = small;
    std::size_t cap = k_small_cap;
    std::size_t sp = 0;
    stack[sp++] = frame{&v, 0};

    while (sp != 0) {
      frame& f = stack[sp - 1];
      const value& cur = *f.v;

      switch (cur.data_.index()) {
        case 0: // null
          out.append("null", 4);
          --sp;
          break;
        case 1: // bool
          if (std::get<bool>(cur.data_)) out.append("true", 4);
          else out.append("false", 5);
          --sp;
          break;
        case 2: { // number
          const auto& n = std::get<detail::owned_number_value>(cur.data_);
          if (n.is_int) {
            detail::dump_int64(out, n.i);
          } else if (const auto tok = n.raw_token(); !tok.empty()) {
            out.append(tok.data(), tok.size());
          } else {
            detail::dump_double(out, n.d);
          }
          --sp;
          break;
        }
        case 3: { // string
          const auto& s = std::get<std::string>(cur.data_);
          detail::dump_escaped(out, s);
          --sp;
          break;
        }
        case 4: { // array
          const auto& a = std::get<value::array>(cur.data_);
          if (f.idx == 0) {
            out.push_back('[');
            if (a.empty()) {
              out.push_back(']');
              --sp;
              break;
            }
            f.idx = detail::dump_compact_array_prefix(out, a.data(), a.size());
          }
          if (f.idx == a.size()) {
            out.push_back(']');
            --sp;
            break;
          }
          if (f.idx > 0) out.push_back(',');
          // Inline scalars to avoid extra stack frames.
          const value& elem = a[f.idx++];
          switch (elem.data_.index()) {
            case 0:
              out.append("null", 4);
              break;
            case 1:
              if (std::get<bool>(elem.data_)) out.append("true", 4);
              else out.append("false", 5);
              break;
            case 2: {
              const auto& n = std::get<detail::owned_number_value>(elem.data_);
              if (n.is_int) {
                detail::dump_int64(out, n.i);
              } else if (const auto tok = n.raw_token(); !tok.empty()) {
                out.append(tok.data(), tok.size());
              } else {
                detail::dump_double(out, n.d);
              }
              break;
            }
            case 3: {
              const auto& s = std::get<std::string>(elem.data_);
              detail::dump_escaped(out, s);
              break;
            }
            default:
              if (sp == cap) {
                const std::size_t new_cap = cap * 2;
                auto grown = detail::internal_array<frame>(new_cap);
                for (std::size_t j = 0; j < cap; ++j) grown[j] = stack[j];
                heap = std::move(grown);
                stack = heap.get();
                cap = new_cap;
              }
              stack[sp++] = frame{&elem, 0};
              break;
          }
          break;
        }
        case 5: { // object
          const auto& o = std::get<value::object>(cur.data_);
          if (f.idx == 0) {
            out.push_back('{');
            if (o.empty()) {
              out.push_back('}');
              --sp;
              break;
            }
          }
          if (f.idx == o.size()) {
            out.push_back('}');
            --sp;
            break;
          }
          if (f.idx > 0) out.push_back(',');
          const auto& kv = o[f.idx++];
          detail::dump_quoted<true>(out, kv.first);
          // Inline scalars to avoid extra stack frames.
          const value& vv = kv.second;
          switch (vv.data_.index()) {
            case 0:
              out.append("null", 4);
              break;
            case 1:
              if (std::get<bool>(vv.data_)) out.append("true", 4);
              else out.append("false", 5);
              break;
            case 2: {
              const auto& n = std::get<detail::owned_number_value>(vv.data_);
              if (n.is_int) {
                detail::dump_int64(out, n.i);
              } else if (const auto tok = n.raw_token(); !tok.empty()) {
                out.append(tok.data(), tok.size());
              } else {
                detail::dump_double(out, n.d);
              }
              break;
            }
            case 3: {
              const auto& s = std::get<std::string>(vv.data_);
              detail::dump_escaped(out, s);
              break;
            }
            default:
              if (sp == cap) {
                const std::size_t new_cap = cap * 2;
                auto grown = detail::internal_array<frame>(new_cap);
                for (std::size_t j = 0; j < cap; ++j) grown[j] = stack[j];
                heap = std::move(grown);
                stack = heap.get();
                cap = new_cap;
              }
              stack[sp++] = frame{&vv, 0};
              break;
          }
          break;
        }
        default:
          out.append("null", 4);
          --sp;
          break;
      }
    }
    return;
  }
  dump_to_pretty(out, v, indent);
}

inline std::string dump(const value& v, bool pretty = false) {
  struct dump_reserve_hints {
    std::size_t compact{0};
    std::size_t pretty{0};
    std::size_t compact_shape{0};
    std::size_t pretty_shape{0};
  };
  thread_local dump_reserve_hints hints;

  std::string out;
  std::size_t& hint = pretty ? hints.pretty : hints.compact;
  const std::size_t items = v.is_array() ? v.as_array().size() :
                            v.is_object() ? v.as_object().size() :
                            v.is_string() ? v.as_string().size() : 0;
  const std::size_t shape = items * 8u + static_cast<std::size_t>(v.type());
  auto& cached_shape = pretty ? hints.pretty_shape : hints.compact_shape;
  if (shape != cached_shape) { hint = 0; cached_shape = shape; }

  std::size_t measured = hint;
  if (hint != 0) {
    detail::maybe_reserve_small_aware(out, hint);
  } else {
    // Reuse the flat array measurement for the parallelism decision.
    constexpr std::size_t max_hint = 16u * 1024u * 1024u;
    if (v.type() == value::kind::array) {
      const auto& a = v.as_array();
      if (a.size() >= 16) {
        if (!a.data()[0].is_number() ||
            (items >= CHJSON_DUMP_MT_MIN_ITEMS && detail::effective_threads(0) > 1)) {
          measured = detail::primitive_array_size(a.data(), items, pretty);
        }
        const std::size_t guess = measured ? measured : std::min<std::size_t>(max_hint, items * 64u + 2u);
        detail::maybe_reserve_small_aware(out, guess);
      }
    } else if (v.type() == value::kind::object) {
      const auto& o = v.as_object();
      if (o.size() >= 16) {
        const std::size_t guess = std::min<std::size_t>(max_hint, o.size() * 64u + 2u);
        detail::maybe_reserve_small_aware(out, guess);
      }
    }
  }

  // Heuristic default dump():
  // - Keep small/medium dumps single-threaded (lower overhead, more stable).
  // - Enable pooled MT dump only when it is likely to pay off.
  bool use_mt = false;
  constexpr std::size_t k_mt_min_items = CHJSON_DUMP_MT_MIN_ITEMS;
  constexpr std::size_t k_mt_min_bytes = CHJSON_DUMP_MT_MIN_BYTES;
  if (detail::effective_threads(0) > 1) {
    if (v.type() == value::kind::array) {
      const auto& a = v.as_array();
      if (a.size() >= k_mt_min_items) {
        const std::size_t est = measured ? measured : detail::estimate_dump_reserve(v, pretty);
        use_mt = (est >= k_mt_min_bytes);
      }
    } else if (v.type() == value::kind::object) {
      const auto& o = v.as_object();
      if (o.size() >= k_mt_min_items) {
        const std::size_t est = (hint != 0) ? hint : detail::estimate_dump_reserve(v, pretty);
        use_mt = (est >= k_mt_min_bytes);
      }
    }
  }

  if (!use_mt) {
    dump_to(out, v, pretty, 0);
  } else {
    dump_mt_options opt;
    opt.pretty = pretty;
    opt.max_threads = 0;
    opt.min_parallel_items = k_mt_min_items;
    opt.max_parallel_depth = 1;
    dump_to_mt(out, v, opt);
  }

  constexpr std::size_t max_hint = 16u * 1024u * 1024u;
  const std::size_t sz = out.size();
  hint = (sz > max_hint) ? max_hint : sz;
  return out;
}

// -----------------------------
// Multithreaded dump (opt-in)
// -----------------------------

namespace detail {

template <class Fn>
inline void parallel_for_chunks(std::size_t n, unsigned threads, Fn&& fn) {
  if (n <= 1 || threads <= 1 || in_pool_worker) {
    fn(0, n);
    return;
  }
  if (static_cast<std::size_t>(threads) > n) threads = static_cast<unsigned>(n);

  const std::size_t base = n / threads;
  const std::size_t rem = n % threads;

  internal_array<std::future<void>> fut(threads);

  detail::future_join_guard<decltype(fut)> join{fut, threads};
  std::size_t begin = 0;
  for (unsigned t = 0; t < threads; ++t) {
    const std::size_t len = base + (t < rem ? 1u : 0u);
    const std::size_t end = begin + len;
    fut[t] = mt_pool().submit([&, begin, end]() { fn(begin, end); });
    begin = end;
  }
  for (unsigned t = 0; t < threads; ++t) fut[t].get();
}

inline bool should_parallelize_container(std::size_t items, unsigned depth, const dump_mt_options& opt, unsigned threads) noexcept {
  if (threads <= 1) return false;
  if (depth >= opt.max_parallel_depth) return false;
  return items != 0 && items >= opt.min_parallel_items;
}

// The workers have finished, so the final byte count is known exactly.
inline void append_dump_chunks(std::string& out, const std::string* chunks, unsigned used,
                               bool commas, char close, int indent = 0) {
  const auto spaces = static_cast<std::size_t>((std::max)(0, indent));
  const std::size_t suffix = 1 + spaces;
  auto size = out.size();
  auto add_size = [&](std::size_t n) {
    if (n > out.max_size() - size) throw std::length_error("chjson: dump too large");
    size += n;
  };
  add_size(suffix);
  if (commas && used) add_size(used - 1);
  for (unsigned i = 0; i < used; ++i) {
    add_size(chunks[i].size());
  }
  if (size > out.capacity()) out.reserve(size);
  for (unsigned i = 0; i < used; ++i) {
    if (commas && i) out.push_back(',');
    out.append(chunks[i]);
  }
  dump_indent(out, indent);
  out.push_back(close);
}

inline void dump_array_pretty_mt(std::string& out, const value::array& a, int indent, unsigned depth, const dump_mt_options& opt, unsigned threads) {
  out.push_back('[');
  if (a.empty()) {
    out.push_back(']');
    return;
  }
  out.push_back('\n');

  const bool par = should_parallelize_container(a.size(), depth, opt, threads);
  if (!par) {
    for (std::size_t i = 0; i < a.size(); ++i) {
      dump_indent(out, indent + 2);
      dump_to(out, a[i], /*pretty=*/true, indent + 2);
      if (i + 1 != a.size()) out.push_back(',');
      out.push_back('\n');
    }
    dump_indent(out, indent);
    out.push_back(']');
    return;
  }

  const unsigned used = threads > static_cast<unsigned>(a.size()) ? static_cast<unsigned>(a.size()) : threads;
  internal_array<std::string> chunks(used);
  {
    const std::size_t n = a.size();
    const std::size_t base = n / used;
    const std::size_t rem = n % used;
    internal_array<std::future<void>> fut(used);
    detail::future_join_guard<decltype(fut)> join{fut, used};
    std::size_t begin = 0;
    for (unsigned t = 0; t < used; ++t) {
      const std::size_t len = base + (t < rem ? 1u : 0u);
      const std::size_t end = begin + len;
      fut[t] = mt_pool().submit([&, t, begin, end]() {
        std::string buf;
        const auto first = detail::dump_pretty_array_prefix(buf, a.data() + begin, end - begin, indent, true, end == a.size());
        for (std::size_t i = begin + first; i < end; ++i) {
          dump_indent(buf, indent + 2);
          dump_to(buf, a[i], /*pretty=*/true, indent + 2);
          if (i + 1 != a.size()) buf.push_back(',');
          buf.push_back('\n');
        }
        chunks[t] = std::move(buf);
      });
      begin = end;
    }
    for (unsigned t = 0; t < used; ++t) fut[t].get();
  }

  detail::append_dump_chunks(out, chunks.get(), used, false, ']', indent);
}

inline void dump_object_pretty_mt(std::string& out, const value::object& o, int indent, unsigned depth, const dump_mt_options& opt, unsigned threads) {
  out.push_back('{');
  if (o.empty()) {
    out.push_back('}');
    return;
  }
  out.push_back('\n');

  const bool par = should_parallelize_container(o.size(), depth, opt, threads);
  if (!par) {
    for (std::size_t i = 0; i < o.size(); ++i) {
      dump_indent(out, indent + 2);
      dump_escaped(out, o[i].first);
      out.append(": ", 2);
      dump_to(out, o[i].second, /*pretty=*/true, indent + 2);
      if (i + 1 != o.size()) out.push_back(',');
      out.push_back('\n');
    }
    dump_indent(out, indent);
    out.push_back('}');
    return;
  }

  const unsigned used = threads > static_cast<unsigned>(o.size()) ? static_cast<unsigned>(o.size()) : threads;
  internal_array<std::string> chunks(used);
  {
    const std::size_t n = o.size();
    const std::size_t base = n / used;
    const std::size_t rem = n % used;
    internal_array<std::future<void>> fut(used);
    detail::future_join_guard<decltype(fut)> join{fut, used};
    std::size_t begin = 0;
    for (unsigned t = 0; t < used; ++t) {
      const std::size_t len = base + (t < rem ? 1u : 0u);
      const std::size_t end = begin + len;
      fut[t] = mt_pool().submit([&, t, begin, end]() {
        std::string buf;
        for (std::size_t i = begin; i < end; ++i) {
          dump_indent(buf, indent + 2);
          dump_escaped(buf, o[i].first);
          buf.append(": ", 2);
          dump_to(buf, o[i].second, /*pretty=*/true, indent + 2);
          if (i + 1 != o.size()) buf.push_back(',');
          buf.push_back('\n');
        }
        chunks[t] = std::move(buf);
      });
      begin = end;
    }
    for (unsigned t = 0; t < used; ++t) fut[t].get();
  }

  detail::append_dump_chunks(out, chunks.get(), used, false, '}', indent);
}

} // namespace detail

inline void dump_to_mt(std::string& out, const value& v, dump_mt_options opt = {}) {
  // Fast reject: only parallelize top-level arrays/objects that are large enough.
  // This keeps default dump() MT-aware while avoiding per-call scheduling overhead
  // in tight loops dumping small values.
  if (opt.max_parallel_depth == 0) {
    dump_to(out, v, opt.pretty, 0);
    return;
  }

  if (v.type() == value::kind::array) {
    if (v.as_array().size() < opt.min_parallel_items) {
      dump_to(out, v, opt.pretty, 0);
      return;
    }
  } else if (v.type() == value::kind::object) {
    if (v.as_object().size() < opt.min_parallel_items) {
      dump_to(out, v, opt.pretty, 0);
      return;
    }
  } else {
    dump_to(out, v, opt.pretty, 0);
    return;
  }

  const unsigned threads = detail::effective_threads(opt.max_threads);
  if (threads <= 1) {
    dump_to(out, v, opt.pretty, 0);
    return;
  }

  // Parallelize only for arrays/objects; everything else uses the existing dump_to.
  if (!opt.pretty) {
    if (v.type() == value::kind::array) {
      const auto& a = v.as_array();
      if (detail::should_parallelize_container(a.size(), /*depth=*/0, opt, threads)) {
        const unsigned used = threads > static_cast<unsigned>(a.size()) ? static_cast<unsigned>(a.size()) : threads;
        detail::internal_array<std::string> chunks(used);
        const std::size_t n = a.size();
        const std::size_t base = n / used;
        const std::size_t rem = n % used;
        detail::internal_array<std::future<void>> fut(used);
        detail::future_join_guard<decltype(fut)> join{fut, used};
        std::size_t begin = 0;
        for (unsigned t = 0; t < used; ++t) {
          const std::size_t len = base + (t < rem ? 1u : 0u);
          const std::size_t end = begin + len;
          fut[t] = detail::mt_pool().submit([&, t, begin, end]() {
            std::string buf;
            const auto first = begin + detail::dump_compact_array_prefix(buf, a.data() + begin, end - begin);
            for (std::size_t i = first; i < end; ++i) {
              if (i != begin) buf.push_back(',');
              dump_to(buf, a[i], /*pretty=*/false, 0);
            }
            chunks[t] = std::move(buf);
          });
          begin = end;
        }
        for (unsigned t = 0; t < used; ++t) fut[t].get();

        out.push_back('[');
        detail::append_dump_chunks(out, chunks.get(), used, true, ']');
        return;
      }
    } else if (v.type() == value::kind::object) {
      const auto& o = v.as_object();
      if (detail::should_parallelize_container(o.size(), /*depth=*/0, opt, threads)) {
        const unsigned used = threads > static_cast<unsigned>(o.size()) ? static_cast<unsigned>(o.size()) : threads;
        detail::internal_array<std::string> chunks(used);
        const std::size_t n = o.size();
        const std::size_t base = n / used;
        const std::size_t rem = n % used;
        detail::internal_array<std::future<void>> fut(used);
        detail::future_join_guard<decltype(fut)> join{fut, used};
        std::size_t begin = 0;
        for (unsigned t = 0; t < used; ++t) {
          const std::size_t len = base + (t < rem ? 1u : 0u);
          const std::size_t end = begin + len;
          fut[t] = detail::mt_pool().submit([&, t, begin, end]() {
            std::string buf;
            for (std::size_t i = begin; i < end; ++i) {
              if (i != begin) buf.push_back(',');
              detail::dump_quoted<true>(buf, o[i].first);
              dump_to(buf, o[i].second, /*pretty=*/false, 0);
            }
            chunks[t] = std::move(buf);
          });
          begin = end;
        }
        for (unsigned t = 0; t < used; ++t) fut[t].get();

        out.push_back('{');
        detail::append_dump_chunks(out, chunks.get(), used, true, '}');
        return;
      }
    }

    dump_to(out, v, /*pretty=*/false, 0);
    return;
  }

  // pretty
  if (v.type() == value::kind::array) {
    const auto& a = v.as_array();
    detail::dump_array_pretty_mt(out, a, /*indent=*/0, /*depth=*/0, opt, threads);
    return;
  }
  if (v.type() == value::kind::object) {
    const auto& o = v.as_object();
    detail::dump_object_pretty_mt(out, o, /*indent=*/0, /*depth=*/0, opt, threads);
    return;
  }

  dump_to(out, v, /*pretty=*/true, 0);
}

inline std::string dump_mt(const value& v, dump_mt_options opt = {}) {
  std::string out;
  // Estimating reserve can cost as much as dumping for tiny values; only do it
  // when it is likely to pay off (large containers).
  if (v.type() == value::kind::array) {
    const auto& a = v.as_array();
    if (a.size() >= 32) detail::maybe_reserve_small_aware(out, detail::estimate_dump_reserve(v, opt.pretty));
  } else if (v.type() == value::kind::object) {
    const auto& o = v.as_object();
    if (o.size() >= 32) detail::maybe_reserve_small_aware(out, detail::estimate_dump_reserve(v, opt.pretty));
  }
  dump_to_mt(out, v, opt);
  return out;
}

// -----------------------------
// PMR arena + in-situ DOM
// -----------------------------

struct owning_view_parser;
class document;

namespace detail {
template<bool InPlace = false, class Parser>
inline bool decode_escaped_string(Parser&, std::string_view&, error&, std::size_t, std::size_t);
}

namespace pmr {

class arena_resource final : public std::pmr::memory_resource {
public:
  explicit arena_resource(std::size_t initial_block_size = 1024)
  : initial_block_size_(initial_block_size) {}

  arena_resource(const arena_resource&) = delete;
  arena_resource& operator=(const arena_resource&) = delete;

  arena_resource(arena_resource&& other) noexcept {
    *this = std::move(other);
  }

  arena_resource& operator=(arena_resource&& other) noexcept {
    if (this == &other) return *this;
    release();
    head_ = other.head_;
    tail_ = other.tail_;
    current_ = other.current_;
    initial_block_size_ = other.initial_block_size_;
    next_block_size_ = other.next_block_size_;
    other.head_ = nullptr;
    other.tail_ = nullptr;
    other.current_ = nullptr;
    other.next_block_size_ = 0;
    return *this;
  }

  ~arena_resource() override { release(); }

  // Clear allocations but keep committed blocks for reuse.
  // This is the typical "bump allocator reset" operation.
  void clear() noexcept {
    if (!head_) {
      // new_block_size() applies the configured minimum on the next allocation.
      next_block_size_ = 0;
      return;
    }
    // Allocation advances monotonically. Reserved blocks after the current
    // block are already unused, even if the previous document was much larger.
    for (block* b = head_; b != current_; b = b->next) b->used = 0;
    current_->used = 0;
    current_ = head_;
    const std::size_t doubled = tail_->size <= (k_max_block_size / 2) ? tail_->size * 2 : k_max_block_size;
    next_block_size_ = (std::max)(min_block_size(), doubled);
  }

  // Reset to empty (frees all blocks).
  void reset() noexcept { release(); }

  // Return wholly unused blocks after a smaller parse/clear. Allocations in
  // blocks still in use never move, so existing DOM views remain valid.
  std::size_t release_unused_blocks() noexcept {
    std::size_t released = 0;
    block** link = &head_;
    tail_ = nullptr;
    while (*link) {
      block* b = *link;
      if (b->used == 0) {
        *link = b->next;
        if (current_ == b) current_ = nullptr;
        released += b->size;
        block::destroy(b);
      } else {
        tail_ = b;
        link = &b->next;
      }
    }
    if (!current_) current_ = head_;
    next_block_size_ = tail_ ? (tail_->size <= k_max_block_size / 2 ? tail_->size * 2 : k_max_block_size)
                             : min_block_size();
    return released;
  }

  std::size_t blocks() const noexcept {
    std::size_t n = 0;
    for (block* b = head_; b != nullptr; b = b->next) ++n;
    return n;
  }
  std::size_t bytes_committed() const noexcept {
    std::size_t sum = 0;
    for (block* b = head_; b != nullptr; b = b->next) sum += b->size;
    return sum;
  }
  std::size_t bytes_used() const noexcept {
    std::size_t sum = 0;
    for (block* b = head_; b != nullptr; b = b->next) sum += b->used;
    return sum;
  }

  // Ensure at least `bytes` of backing storage is committed.
  // This can dramatically reduce the number of heap allocations when parsing
  // into a fresh document (where the arena would otherwise grow via many small
  // blocks).
  void reserve_bytes(std::size_t bytes) {
    if (bytes == 0) return;
    std::size_t committed = bytes_committed();
    if (committed >= bytes) {
      // Ensure growth state isn't stuck at 0 when reusing cached blocks.
      if (next_block_size_ == 0) {
        if (tail_) {
          const std::size_t doubled = tail_->size <= (k_max_block_size / 2) ? (tail_->size * 2) : k_max_block_size;
          next_block_size_ = doubled < min_block_size() ? min_block_size() : doubled;
        } else {
          next_block_size_ = min_block_size();
        }
      }
      return;
    }

    // Do not advance current_ while reserving; keep allocation starting point.
    while (committed < bytes) {
      const std::size_t need = bytes - committed;
      const std::size_t block_size = new_block_size(need);

      block* nb = block::create(block_size);
      if (!head_) {
        head_ = tail_ = nb;
      } else {
        tail_->next = nb;
        tail_ = nb;
      }
      committed += block_size;
    }

    if (!current_) current_ = head_;
  }

  bool try_expand(void* allocation, std::size_t old_bytes, std::size_t new_bytes) noexcept {
    if (!current_ || !allocation || new_bytes < old_bytes || old_bytes > current_->used) return false;
    auto* last = current_->data() + current_->used - old_bytes;
    if (allocation != last || new_bytes - old_bytes > current_->size - current_->used) return false;
    current_->used += new_bytes - old_bytes;
    return true;
  }

  void release() noexcept {
    block* b = head_;
    while (b) {
      block* next = b->next;
      block::destroy(b);
      b = next;
    }
    head_ = nullptr;
    tail_ = nullptr;
    current_ = nullptr;
    next_block_size_ = 0;
  }

private:
  // Naturally align the payload, including on 32-bit targets whose three-field
  // header would otherwise consume padding from an exact DOM array reserve.
  struct alignas(std::max_align_t) block {
    std::size_t size{0};
    std::size_t used{0};
    block* next{nullptr};

    std::byte* data() noexcept { return reinterpret_cast<std::byte*>(this + 1); }
    const std::byte* data() const noexcept { return reinterpret_cast<const std::byte*>(this + 1); }

    static block* create(std::size_t block_size) {
      if (block_size > (std::numeric_limits<std::size_t>::max)() - sizeof(block)) throw std::bad_alloc();
      block* nb = new (detail::chjson_allocate(sizeof(block) + block_size, alignof(block))) block;
      nb->size = block_size;
      nb->used = 0;
      nb->next = nullptr;
      return nb;
    }

    static void destroy(block* b) noexcept {
      if (!b) return;
      detail::chjson_deallocate(b, sizeof(block) + b->size, alignof(block));
    }
  };

  block* head_{nullptr};
  block* tail_{nullptr};
  block* current_{nullptr};
  std::size_t initial_block_size_{1024};
  std::size_t next_block_size_{0};

  static constexpr std::size_t k_default_initial_block_size = 1024u;
  static constexpr std::size_t k_max_block_size = 32u * 1024u * 1024u;

  template<bool InPlace, class Parser>
  friend bool chjson::detail::decode_escaped_string(Parser&, std::string_view&, error&, std::size_t, std::size_t);
  friend struct chjson::owning_view_parser;
  friend class chjson::document;

  std::pair<std::size_t, std::size_t> storage_usage() const noexcept {
    // Accumulate capacity and used bytes together, in block-header order.
    std::array<std::size_t, 2> sums{};
    for (const auto* b = head_; b; b = b->next) {
      const std::array<std::size_t, 2> counts{b->size, b->used};
      for (unsigned i = 0; i < sums.size(); ++i) sums[i] += counts[i];
    }
    return {sums[1], sums[0]};
  }

  char* allocate_chars(std::size_t n) {
    if (current_ && n <= current_->size - current_->used) {
      auto* ptr = current_->data() + current_->used;
      current_->used += n;
      return reinterpret_cast<char*>(ptr);
    }
    return static_cast<char*>(allocate(n, alignof(char)));
  }

  std::size_t min_block_size() const noexcept {
    return initial_block_size_ ? initial_block_size_ : k_default_initial_block_size;
  }

  std::size_t new_block_size(std::size_t min_needed) noexcept {
    const std::size_t min_block = min_block_size();
    if (next_block_size_ == 0) next_block_size_ = min_block;

    std::size_t growth = next_block_size_;
    if (growth < min_block) growth = min_block;
    if (growth > k_max_block_size) growth = k_max_block_size;

    const std::size_t block_size = (min_needed > growth) ? min_needed : growth;

    // Geometric growth up to 32MiB; huge single allocations do not increase the cap.
    if (block_size >= k_max_block_size) {
      next_block_size_ = k_max_block_size;
    } else {
      const std::size_t doubled = (block_size <= (k_max_block_size / 2)) ? (block_size * 2) : k_max_block_size;
      next_block_size_ = doubled < min_block ? min_block : doubled;
    }

    return block_size;
  }

  void* do_allocate(std::size_t bytes, std::size_t alignment) override {
    if (bytes == 0) bytes = 1;
    if (alignment == 0) alignment = alignof(std::max_align_t);
    if ((alignment & (alignment - 1)) != 0) {
      // alignment must be power-of-two per pmr contract
      throw std::bad_alloc();
    }

    auto try_block = [&](block* b) -> void* {
      if (!b) return nullptr;
      std::uintptr_t base = reinterpret_cast<std::uintptr_t>(b->data()) + b->used;
      std::uintptr_t aligned = (base + (alignment - 1)) & ~(static_cast<std::uintptr_t>(alignment) - 1u);
      const std::size_t padding = static_cast<std::size_t>(aligned - base);
      if (padding <= b->size - b->used && bytes <= b->size - b->used - padding) {
        b->used += padding + bytes;
        return reinterpret_cast<void*>(aligned);
      }
      return nullptr;
    };

    // Try current and subsequent existing blocks first.
    for (block* b = current_ ? current_ : head_; b != nullptr; b = b->next) {
      if (void* p = try_block(b)) {
        current_ = b;
        return p;
      }
    }

    // Need a new block.
    if (bytes > (std::numeric_limits<std::size_t>::max)() - alignment) throw std::bad_alloc();
    const std::size_t min_needed = bytes + alignment;
    const std::size_t block_size = new_block_size(min_needed);

    block* nb = block::create(block_size);
    if (!head_) {
      head_ = tail_ = nb;
    } else {
      tail_->next = nb;
      tail_ = nb;
    }
    current_ = nb;

    // Allocate from the fresh block.
    if (void* p = try_block(nb)) return p;
    throw std::bad_alloc();
  }

  void do_deallocate(void*, std::size_t, std::size_t) override {
    // monotonic: no-op
  }

  bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
    return this == &other;
  }
};

} // namespace pmr

namespace detail {
struct flat_array_info {
  std::size_t items{0}; // Zero means nested, string-containing, or unterminated.
  bool has_fp{false};
};

// Sizing pass only: the parser still validates every token and delimiter.
// Stop at nested containers/strings so their commas cannot inflate root storage.
inline flat_array_info inspect_flat_array(const char* data, std::size_t size, std::size_t pos) noexcept {
  flat_array_info info{1, false};
  while (pos < size) {
    while (size - pos >= 32) {
      unsigned char stop = 0, fp = 0, commas = 0;
      for (unsigned j = 0; j < 32; ++j) {
        const auto c = static_cast<unsigned char>(data[pos + j]);
        const auto folded = c | 0x20;
        stop |= static_cast<unsigned char>((c == '"') | (folded == '{') | (folded == '}'));
        fp |= static_cast<unsigned char>((c == '.') | (folded == 'e'));
        commas += static_cast<unsigned char>(c == ',');
      }
      if (stop) break;
      info.items += commas;
      info.has_fp |= fp != 0;
      pos += 32;
    }
    // Portable SWAR fast path: skip word-aligned blocks that contain no
    // structural byte, counting separators (and spotting floats) on the way.
    while (size - pos >= 8) {
      const std::uint64_t v = swar_load(data + pos);
      const std::uint64_t stop = swar_eq(v, '"') | swar_eq(v, '[') | swar_eq(v, '{') |
                                 swar_eq(v, '}') | swar_eq(v, ']');
      if (stop != 0ull) break;
      // Exact eq: the population count below must not include spurious lanes.
      info.items += swar_popcount64(swar_eq(v, ','));
      if (!info.has_fp) {
        info.has_fp = (swar_eq_fast(v, '.') | swar_eq_fast(v, 'e') | swar_eq_fast(v, 'E')) != 0ull;
      }
      pos += 8;
    }
    if (pos == size) break;
    const char c = data[pos++];
    if (c == ']') return info;
    if (c == '[' || c == '{' || c == '}' || c == '"') return {};
    if (c == ',') ++info.items;
    if (c == '.' || c == 'e' || c == 'E') info.has_fp = true;
  }
  return {};
}

// Count compact literal arrays only. Other arrays and diagnostics use
// the ordinary parser. No token storage or speculative allocation is needed.
inline std::size_t count_literals(const char* p, const char* last) noexcept {
  std::size_t count = 0;
  while (last - p >= 5) {
    if (std::memcmp(p, "true", 4) == 0 || std::memcmp(p, "null", 4) == 0)
      p += 4;
    else if (last - p >= 6 && std::memcmp(p, "false", 5) == 0)
      p += 5;
    else
      break;
    ++count;
    if (*p == ']') return count;
    if (*p++ != ',') break;
  }
  return 0;
}

// A long first and last string can surround many short ones. Keep
// the original estimate if an interior window contains more than
// one pair of quotes. This affects sizing only, never validation.
inline bool sparse_string_array(const char* data, std::size_t size) noexcept {
  if (std::memchr(data + size - 4096, '"', 4094)) return false;
  for (unsigned k = 1; k <= 3; ++k) {
    const char* p = data + (size / 4) * k - 512;
    const char* end = p + 1024;
    for (unsigned j = 0; j < 3; ++j) {
      const auto* quote = static_cast<const char*>(std::memchr(p, '"', end - p));
      if (!quote) break;
      if (j == 2) return false;
      p = quote + 1;
    }
  }
  return true;
}

inline std::size_t estimate_array_items(const char* data, std::size_t size, std::size_t pos,
                                        bool* literals = nullptr) noexcept {
  if (literals) *literals = false;
  if (pos >= size) return 0;
  const char first = data[pos];
  if (size - pos >= 1024u && is_literal_start(first)) {
    const auto count = count_literals(data + pos, data + size);
    if (count) {
      if (literals) *literals = true;
      return count;
    }
  }
  if ((first == '-' || is_digit(first)) && size - pos >= 1024u) {
    const auto flat = inspect_flat_array(data, size, pos);
    if (flat.items) return flat.items;
  }
  std::size_t bytes_per_item = first == '-' || is_digit(first) ? 20u : 64u;
  if (first == '"') {
    const std::size_t probe = (std::min)(size - pos - 1, std::size_t{4096});
    const char* begin = data + pos + 1;
    const char* end = begin + probe;
    for (const char* cursor = begin; cursor < end;) {
      const auto* quote = static_cast<const char*>(std::memchr(cursor, '"', static_cast<std::size_t>(end - cursor)));
      if (!quote) {
        // When even the probe is inside the first string, the default
        // 64 bytes per element can overestimate the array by orders of magnitude.
        if (probe == 4096 && size - pos >= probe * 2 &&
            sparse_string_array(data + pos, size - pos))
          bytes_per_item = probe + 3;
        break;
      }
      const char* slash = quote;
      while (slash > begin && slash[-1] == '\\') --slash;
      if ((static_cast<std::size_t>(quote - slash) & 1u) == 0) {
        bytes_per_item = (std::max)(bytes_per_item, static_cast<std::size_t>(quote - data - pos) + 2);
        break;
      }
      cursor = quote + 1;
    }
  }
  return (size - pos) / bytes_per_item;
}

inline std::uint32_t grow_capacity(std::uint32_t cap, std::uint32_t want) {
  std::uint32_t next = cap ? cap : 4u;
  while (next < want) {
    const std::uint32_t step = next < 1024u ? next : next / 2u;
    if (next > (std::numeric_limits<std::uint32_t>::max)() - step) return want;
    next += step;
  }
  return next;
}

// Initial element capacity for containers whose final size is not known yet.
//
// Deliberately 2 rather than 4: when a container is still the newest arena
// allocation, growing it is served by arena_resource::try_expand(), which only
// advances the block's bump pointer and copies nothing. A larger fixed reserve
// therefore buys almost nothing on the hot path, while costing a full extra
// element slot for every 1- and 2-element container -- which dominate real
// JSON (e.g. `{"a":[],"b":{}}` or `{"k":1}`). Measured arena reduction for such
// payloads is roughly half the container storage.
inline constexpr std::uint32_t k_initial_container_capacity = 2u;
template <class T>
inline T* grow_storage(std::pmr::memory_resource* mr, T* old, std::uint32_t size,
                       std::uint32_t cap, std::uint32_t next,
                       pmr::arena_resource* arena_hint = nullptr) {
  if (next > (std::numeric_limits<std::size_t>::max)() / sizeof(T)) throw std::bad_alloc();
  const std::size_t bytes = sizeof(T) * static_cast<std::size_t>(next);
  static_assert(std::is_trivially_copyable_v<T>, "arena storage requires trivial values");
  if (old) {
    // Container growth happens once per small container, i.e. tens of thousands
    // of times for a modest document, so recovering the arena here with an RTTI
    // probe would show up directly in the profile. Parsers that already know the
    // resource is the document arena pass `arena_hint` and skip the probe.
    auto* arena = arena_hint;
#if defined(__cpp_rtti) || defined(_CPPRTTI)
    if (!arena) arena = dynamic_cast<pmr::arena_resource*>(mr);
#endif
    if (arena && arena->try_expand(old, sizeof(T) * static_cast<std::size_t>(cap), bytes)) return old;
  }
  auto* data = static_cast<T*>(mr->allocate(bytes, alignof(T)));
  if (size) std::uninitialized_copy_n(old, size, data);
  if (old) mr->deallocate(old, sizeof(T) * static_cast<std::size_t>(cap), alignof(T));
  return data;
}

} // namespace detail

struct sv_raw_view {
  const char* data;
  std::uint32_t size;
  std::uint32_t _pad0;
  std::uint32_t _pad1;
  std::uint32_t _tag;
};

struct sv_number_value {
  // NOTE: This type must be trivially default constructible because it lives in
  // a union inside sv_value.
  //
  // Layout note (performance): sv_value size is dominated by the number payload.
  // Pack number flags into the high bits of raw.size to keep sv_number_value small.
  // raw.size low 30 bits: raw token size (0..(1<<30)-1)
  // raw.size bit 30: is_int
  // raw.size bit 31: has_double
  // Stores either:
  // - int64 bits when is_int()==true
  // - double bits when has_double()==true
  // When the value is a float token and has_double()==false, payload is unspecified.
  mutable std::uint64_t payload;
  const char* raw_data;
  mutable std::uint32_t raw_size_flags;
  std::uint32_t _tag;

  std::int64_t int_value() const noexcept {
    std::int64_t x;
    std::memcpy(&x, &payload, sizeof(x));
    return x;
  }

  void set_int_value(std::int64_t v) const noexcept {
    std::memcpy(&payload, &v, sizeof(v));
  }

  double double_value() const noexcept {
    double x;
    std::memcpy(&x, &payload, sizeof(double));
    return x;
  }

  void set_double_value(double v) const noexcept {
    std::memcpy(&payload, &v, sizeof(double));
  }

  static constexpr std::uint32_t k_size_mask = (1u << 30) - 1u;
  static constexpr std::uint32_t k_is_int = 1u << 30;
  static constexpr std::uint32_t k_has_double = 1u << 31;

  std::uint32_t raw_size() const noexcept { return raw_size_flags & k_size_mask; }
  bool has_raw() const noexcept { return raw_data != nullptr && raw_size() != 0; }
  bool is_int() const noexcept { return (raw_size_flags & k_is_int) != 0; }
  bool has_double() const noexcept { return (raw_size_flags & k_has_double) != 0; }

  void set_is_int(bool v) noexcept {
    if (v) raw_size_flags |= k_is_int;
    else raw_size_flags &= ~k_is_int;
  }

  void set_has_double(bool v) const noexcept {
    if (v) raw_size_flags |= k_has_double;
    else raw_size_flags &= ~k_has_double;
  }

  void set_raw_span(const char* p, std::uint32_t n) noexcept {
    raw_data = p;
    raw_size_flags = (raw_size_flags & ~k_size_mask) | (n & k_size_mask);
  }
};

namespace detail {

// Slow path for sv_value::as_double*(): parse raw token and cache the resulting double.
// Kept out-of-line to keep hot numeric access small and more optimizer-friendly.
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__clang__) || defined(__GNUC__)
__attribute__((noinline))
#endif
inline double parse_double_and_cache(const sv_number_value& n) {
  const std::uint32_t flags = n.raw_size_flags;
  const std::uint32_t raw_n = flags & sv_number_value::k_size_mask;
  if (n.raw_data != nullptr && raw_n != 0) {
    n.set_double_value(detail::parse_double(std::string_view(n.raw_data, raw_n)));
    n.set_has_double(true);
    return n.double_value();
  }
  return n.double_value();
}

} // namespace detail

struct sv_value;
struct sv_member;
struct sv_array_view;
struct sv_object_view;

struct sv_value {
  enum class kind : std::uint8_t { null, boolean, number, string, array, object };

  struct array_data {
    sv_value* data;
    std::uint32_t size;
    std::uint32_t cap;
    std::uint32_t _pad;
    std::uint32_t _tag;
  };

  struct object_data {
    sv_member* data;
    std::uint32_t size;
    std::uint32_t cap;
    std::uint32_t _pad;
    std::uint32_t _tag;
  };

  union {
    bool b;
    sv_number_value num;
    sv_raw_view s;
    array_data a;
    object_data o;
  } u;

  static constexpr std::size_t k_tag_offset = offsetof(array_data, _tag);
  static_assert(k_tag_offset == offsetof(object_data, _tag) &&
                k_tag_offset == offsetof(sv_raw_view, _tag) &&
                k_tag_offset == offsetof(sv_number_value, _tag), "inconsistent DOM tag layout");

  kind type() const noexcept {
    // Store kind in padding; load a single byte (hot).
    const auto* p = reinterpret_cast<const unsigned char*>(reinterpret_cast<const std::byte*>(&u) + k_tag_offset);
    return static_cast<kind>(*p);
  }

  void set_kind(kind kk) noexcept {
    auto* p = reinterpret_cast<unsigned char*>(reinterpret_cast<std::byte*>(&u) + k_tag_offset);
    *p = static_cast<unsigned char>(kk);
  }

  sv_value() noexcept {
    u.a = {};
    set_kind(kind::null);
  }
  sv_value(std::nullptr_t) noexcept {
    u.a = {};
    set_kind(kind::null);
  }
  explicit sv_value(bool vb) {
    u.a = {};
    u.b = vb;
    set_kind(kind::boolean);
  }
  explicit sv_value(const char* vs) : sv_value(std::string_view(vs)) {}
  explicit sv_value(std::string_view vs) {
    if (vs.size() > (std::numeric_limits<std::uint32_t>::max)()) throw std::bad_alloc();
    u.s = {};
    u.s.data = vs.data();
    u.s.size = static_cast<std::uint32_t>(vs.size());
    set_kind(kind::string);
  }

  static sv_value make_array(std::pmr::memory_resource*) {
    sv_value v;
    v.u.a = {};
    v.set_kind(kind::array);
    return v;
  }

  static sv_value make_object(std::pmr::memory_resource*) {
    sv_value v;
    v.u.o = {};
    v.set_kind(kind::object);
    return v;
  }

  static sv_value integer(std::int64_t vi) {
    sv_value v;
    v.u.num = {};
    v.u.num.set_int_value(vi);
    v.u.num.raw_data = nullptr;
    v.u.num.raw_size_flags = 0;
    v.u.num.set_is_int(true);
    v.u.num.set_has_double(false);
    v.set_kind(kind::number);
    return v;
  }

  static sv_value number(double vd) {
    sv_value v;
    v.u.num = {};
    v.u.num.set_double_value(vd);
    v.u.num.raw_data = nullptr;
    v.u.num.raw_size_flags = 0;
    v.u.num.set_is_int(false);
    v.u.num.set_has_double(true);
    v.set_kind(kind::number);
    return v;
  }

  static sv_value number_token(std::string_view token) {
    if (token.size() > sv_number_value::k_size_mask) throw std::bad_alloc();
    sv_value v;
    v.u.num = {};
    v.u.num.raw_data = nullptr;
    v.u.num.raw_size_flags = 0;
    v.u.num.set_is_int(false);
    v.u.num.set_has_double(false);
    v.u.num.set_raw_span(token.data(), static_cast<std::uint32_t>(token.size()));
    v.u.num.payload = 0;
    v.set_kind(kind::number);
    return v;
  }

  static sv_value number_token_with_double(std::string_view token, double vd) {
    if (token.size() > sv_number_value::k_size_mask) throw std::bad_alloc();
    sv_value v;
    v.u.num = {};
    v.u.num.raw_data = nullptr;
    v.u.num.raw_size_flags = 0;
    v.u.num.set_is_int(false);
    v.u.num.set_has_double(true);
    v.u.num.set_raw_span(token.data(), static_cast<std::uint32_t>(token.size()));
    v.u.num.set_double_value(vd);
    v.set_kind(kind::number);
    return v;
  }

  bool is_null() const noexcept { return type() == kind::null; }
  bool is_bool() const noexcept { return type() == kind::boolean; }
  bool is_number() const noexcept { return type() == kind::number; }
  bool is_string() const noexcept { return type() == kind::string; }
  bool is_array() const noexcept { return type() == kind::array; }
  bool is_object() const noexcept { return type() == kind::object; }

  bool as_bool() const {
    if (!is_bool()) throw std::runtime_error("chjson: not bool");
    return u.b;
  }

  bool is_int() const noexcept {
    if (!is_number()) return false;
    return u.num.is_int();
  }

  std::int64_t as_int() const {
    if (!is_number() || !u.num.is_int()) throw std::runtime_error("chjson: number is not int");
    return u.num.int_value();
  }

  double as_double() const {
    if (!is_number()) throw std::runtime_error("chjson: not number");
    const auto& n = u.num;
    const std::uint32_t flags = n.raw_size_flags;
    if ((flags & sv_number_value::k_has_double) != 0) return n.double_value();
    if ((flags & sv_number_value::k_is_int) != 0) return static_cast<double>(n.int_value());
    return detail::parse_double_and_cache(n);
  }

  // Fast path: assumes this value is a number.
  // Undefined behavior if called when !is_number().
  double as_double_unchecked() const {
    const auto& n = u.num;
    const std::uint32_t flags = n.raw_size_flags;
    if ((flags & sv_number_value::k_has_double) != 0) return n.double_value();
    if ((flags & sv_number_value::k_is_int) != 0) return static_cast<double>(n.int_value());
    return detail::parse_double_and_cache(n);
  }

  std::string_view as_string_view() const {
    if (!is_string()) throw std::runtime_error("chjson: not string");
    return std::string_view(u.s.data, u.s.size);
  }

  sv_array_view as_array() const;
  sv_object_view as_object() const;

  // `arena_hint` is an optional arena_resource for `mr` that the caller already
  // knows (for example the document arena). Passing it lets container growth try
  // to expand in place without an RTTI probe; nullptr selects the generic path.
  void array_reserve(std::pmr::memory_resource* mr, std::uint32_t new_cap,
                     pmr::arena_resource* arena_hint = nullptr) {
    if (!is_array()) throw std::runtime_error("chjson: not array");
    if (new_cap <= u.a.cap) return;
    u.a.data = detail::grow_storage(mr, u.a.data, u.a.size, u.a.cap, new_cap, arena_hint);
    u.a.cap = new_cap;
  }

  void array_push_back(std::pmr::memory_resource* mr, sv_value&& v,
                       pmr::arena_resource* arena_hint = nullptr) {
    if (!is_array()) throw std::runtime_error("chjson: not array");
    const sv_value copy = v;
    if (u.a.size == (std::numeric_limits<std::uint32_t>::max)()) throw std::bad_alloc();
    if (u.a.size == u.a.cap) array_reserve(mr, detail::grow_capacity(u.a.cap, u.a.size + 1u), arena_hint);
    new (&u.a.data[u.a.size]) sv_value(copy);
    ++u.a.size;
  }

  void object_reserve(std::pmr::memory_resource* mr, std::uint32_t new_cap,
                      pmr::arena_resource* arena_hint = nullptr);
  void object_emplace_back(std::pmr::memory_resource* mr, std::string_view key, sv_value&& v,
                           pmr::arena_resource* arena_hint = nullptr);

  const sv_value* find(std::string_view key) const noexcept;
  sv_value* find(std::string_view key) noexcept;

  friend class document;
  friend class view_document;
  friend void dump_to(std::string&, const sv_value&, bool, int);
};

struct sv_member {
  std::string_view first{};
  sv_value second{nullptr};
};

static_assert(sizeof(void*) != 8 || sizeof(sv_value) == 24, "expected compact sv_value on 64-bit");
static_assert(sizeof(void*) != 8 || sizeof(sv_member) == 40, "expected compact sv_member on 64-bit");

struct sv_array_view {
  const sv_value* data{nullptr};
  std::size_t n{0};

  bool empty() const noexcept { return n == 0; }
  std::size_t size() const noexcept { return n; }
  const sv_value& operator[](std::size_t idx) const { return data[idx]; }

  const sv_value* begin() const noexcept { return data; }
  const sv_value* end() const noexcept { return n ? data + n : data; }
};

struct sv_object_kv {
  std::string_view first{};
  const sv_value& second;
};

struct sv_object_view {
  const sv_member* data{nullptr};
  std::size_t n{0};

  bool empty() const noexcept { return n == 0; }
  std::size_t size() const noexcept { return n; }

  sv_object_kv operator[](std::size_t idx) const { return {data[idx].first, data[idx].second}; }

  struct iterator {
    const sv_member* p{nullptr};
    sv_object_kv operator*() const { return {p->first, p->second}; }
    iterator& operator++() {
      ++p;
      return *this;
    }
    bool operator!=(const iterator& o) const { return p != o.p; }
  };

  iterator begin() const { return iterator{data}; }
  iterator end() const { return iterator{n ? data + n : data}; }
};

inline sv_array_view sv_value::as_array() const {
  if (!is_array()) throw std::runtime_error("chjson: not array");
  return sv_array_view{u.a.data, u.a.size};
}

inline sv_object_view sv_value::as_object() const {
  if (!is_object()) throw std::runtime_error("chjson: not object");
  return sv_object_view{u.o.data, u.o.size};
}

inline void sv_value::object_reserve(std::pmr::memory_resource* mr, std::uint32_t new_cap,
                                     pmr::arena_resource* arena_hint) {
  if (!is_object()) throw std::runtime_error("chjson: not object");
  if (new_cap <= u.o.cap) return;
  u.o.data = detail::grow_storage(mr, u.o.data, u.o.size, u.o.cap, new_cap, arena_hint);
  u.o.cap = new_cap;
}

inline void sv_value::object_emplace_back(std::pmr::memory_resource* mr, std::string_view key, sv_value&& v,
                                          pmr::arena_resource* arena_hint) {
  if (!is_object()) throw std::runtime_error("chjson: not object");
  const sv_value copy = v;
  if (u.o.size == (std::numeric_limits<std::uint32_t>::max)()) throw std::bad_alloc();
  if (u.o.size == u.o.cap) object_reserve(mr, detail::grow_capacity(u.o.cap, u.o.size + 1u), arena_hint);
  new (&u.o.data[u.o.size]) sv_member{key, copy};
  ++u.o.size;
}

inline const sv_value* sv_value::find(std::string_view key) const noexcept {
  if (!is_object()) return nullptr;
  const sv_member* m = u.o.data;
  const std::size_t n = u.o.size;
  for (std::size_t idx = 0; idx < n; ++idx) {
    if (m[idx].first == key) return &m[idx].second;
  }
  return nullptr;
}

inline sv_value* sv_value::find(std::string_view key) noexcept {
  if (!is_object()) return nullptr;
  sv_member* m = u.o.data;
  const std::size_t n = u.o.size;
  for (std::size_t idx = 0; idx < n; ++idx) {
    if (m[idx].first == key) return &m[idx].second;
  }
  return nullptr;
}

namespace detail {
#if CHJSON_USE_TLS_PARSE_CACHE
struct mt_parse_tls_cache {
  detail::chjson_byte_ptr backing;
  std::size_t backing_size{0};

  std::pmr::monotonic_buffer_resource* resources{nullptr};
  unsigned resources_count{0};

  ~mt_parse_tls_cache() noexcept {
    if (resources != nullptr) {
      for (unsigned i = 0; i < resources_count; ++i) resources[i].~monotonic_buffer_resource();
      detail::chjson_deallocate(resources, sizeof(std::pmr::monotonic_buffer_resource) * static_cast<std::size_t>(resources_count),
                                alignof(std::pmr::monotonic_buffer_resource));
    }
  }
};

struct document_tls_cache {
  std::string buffer;
  pmr::arena_resource arena;
  mt_parse_tls_cache mt;
};

inline document_tls_cache& document_stash() {
  thread_local document_tls_cache stash;
  return stash;
}

inline std::string& document_buffer_stash() { return document_stash().buffer; }
inline pmr::arena_resource& document_arena_stash() { return document_stash().arena; }
inline mt_parse_tls_cache& document_mt_parse_stash() { return document_stash().mt; }
#endif
} // namespace detail

// Releases idle caches owned by the calling thread. Live documents remain valid.
inline void release_thread_caches() noexcept {
  auto& dump = detail::dump_context_stash();
  std::vector<std::string>{}.swap(dump.chunks);
  std::vector<std::future<void>>{}.swap(dump.futures);
#if CHJSON_USE_TLS_PARSE_CACHE
  std::string{}.swap(detail::document_buffer_stash());
  detail::document_arena_stash().reset();
  auto& mt = detail::document_mt_parse_stash();
  if (mt.resources) {
    for (unsigned i = 0; i < mt.resources_count; ++i) mt.resources[i].~monotonic_buffer_resource();
    detail::chjson_deallocate(mt.resources, sizeof(std::pmr::monotonic_buffer_resource) * mt.resources_count,
                             alignof(std::pmr::monotonic_buffer_resource));
    mt.resources = nullptr;
    mt.resources_count = 0;
  }
  mt.backing.reset();
  mt.backing_size = 0;
#endif
  auto& scratch = detail::long_number_scratch();
  if (scratch.buf) detail::chjson_deallocate(scratch.buf, scratch.cap, alignof(char));
  scratch.buf = nullptr;
  scratch.cap = 0;
}

struct document_parse_result;

// Capacity accounting, not process RSS or allocator metadata. String capacity
// includes the implementation's inline storage, and excludes the terminator.
struct document_memory_usage {
  std::size_t arena_used{0};
  std::size_t arena_capacity{0};
  std::size_t input_capacity{0};
  std::size_t parallel_capacity{0};
  std::size_t parallel_resource_bytes{0};
};

class document {
public:
#if CHJSON_USE_TLS_PARSE_CACHE
  document() : mt_parse_resources_(nullptr, mt_parse_resources_deleter{}) {
    // Reuse the last freed buffer on this thread to reduce heap churn for
    // repeated single-shot parse() calls that return a fresh document.
    auto& cache = detail::document_stash();
    auto& stash = cache.buffer;
    if (stash.capacity() > buffer_.capacity()) {
      buffer_.swap(stash);
      stash.clear();
    }

    auto& arena_stash = cache.arena;
    if (arena_stash.bytes_committed() != 0) {
      arena_ = std::move(arena_stash);
    }

    // Optional: reuse MT-parse backing/resources from this thread.
    // This reduces heap churn for workloads that repeatedly call parse() where
    // the MT path is taken.
    auto& mt_stash = cache.mt;
    if (mt_stash.backing_size != 0 && mt_stash.backing) {
      mt_parse_backing_.swap(mt_stash.backing);
      mt_parse_storage_size_ = mt_stash.backing_size;
      mt_stash.backing_size = 0;
    }

    if (mt_stash.resources != nullptr && mt_stash.resources_count != 0) {
      std::pmr::monotonic_buffer_resource* p = mt_stash.resources;
      const unsigned n = mt_stash.resources_count;
      mt_stash.resources = nullptr;
      mt_stash.resources_count = 0;
      mt_parse_resources_ = decltype(mt_parse_resources_)(p, mt_parse_resources_deleter{n});
    }
  }
#else
  document() : mt_parse_resources_(nullptr, mt_parse_resources_deleter{}) {}
#endif
  explicit document(std::string json) : buffer_(std::move(json)), mt_parse_resources_(nullptr, mt_parse_resources_deleter{}) {
    reserve_buffer(buffer_.size());
  }

#if CHJSON_USE_TLS_PARSE_CACHE
  ~document() noexcept {
    auto& cache = detail::document_stash();
    // Keep at most one cached buffer per thread (bounded by capacity).
    constexpr std::size_t max_cached_capacity = static_cast<std::size_t>(CHJSON_TLS_PARSE_BUFFER_MAX);
    if (buffer_.capacity() <= max_cached_capacity) {
      auto& stash = cache.buffer;
      if (stash.capacity() < buffer_.capacity()) {
        stash.swap(buffer_);
        stash.clear();
      }
    }

    // Similarly, cache arena blocks to avoid repeated heap churn for
    // parse() patterns that construct/destroy documents in a tight loop.
    // Parallel roots have a separate allocation pattern. Keep them out of
    // the serial cache even when no worker resources were needed.
    if (!mt_parse_storage_size_) {
      constexpr std::size_t max_cached_arena = static_cast<std::size_t>(CHJSON_TLS_PARSE_ARENA_MAX);
      const std::size_t committed = arena_.bytes_committed();
      if (committed != 0 && committed <= max_cached_arena) {
        auto& arena_stash = cache.arena;
        if (arena_stash.bytes_committed() < committed) {
          arena_stash = std::move(arena_);
          arena_stash.clear();
        }
      }
    }

    // Cache MT parse backing/resources to reduce allocations for repeated MT parses.
    // Keep at most one set per thread.
    if (mt_parse_backing_ || mt_parse_resources_) {
      auto& mt_stash = cache.mt;

      if (mt_parse_backing_) {
        constexpr std::size_t max_cached_backing = static_cast<std::size_t>(CHJSON_TLS_PARSE_MT_BACKING_MAX);
        if (mt_parse_storage_size_ != 0 && mt_parse_storage_size_ <= max_cached_backing) {
          if (mt_stash.backing_size < mt_parse_storage_size_) {
            mt_stash.backing.swap(mt_parse_backing_);
            mt_stash.backing_size = mt_parse_storage_size_;
          }
        }
      }

      if (mt_parse_resources_) {
        const unsigned n = mt_parse_resources_.get_deleter().count;
        constexpr unsigned max_cached_n = static_cast<unsigned>(CHJSON_TLS_PARSE_MT_RESOURCES_MAX);
        if (n != 0 && n <= max_cached_n) {
          if (mt_stash.resources_count < n) {
            if (mt_stash.resources != nullptr) {
              for (unsigned i = 0; i < mt_stash.resources_count; ++i) mt_stash.resources[i].~monotonic_buffer_resource();
              detail::chjson_deallocate(mt_stash.resources,
                                        sizeof(std::pmr::monotonic_buffer_resource) * static_cast<std::size_t>(mt_stash.resources_count),
                                        alignof(std::pmr::monotonic_buffer_resource));
              mt_stash.resources = nullptr;
              mt_stash.resources_count = 0;
            }

            // Transfer ownership out of the document without deleting.
            mt_stash.resources = mt_parse_resources_.release();
            mt_stash.resources_count = n;
          }
        }
      }
    }
  }
#else
  ~document() = default;
#endif

  // Reuse this document for another parse. Keeps arena blocks unless you call reset().
  void clear() noexcept {
    root_ = sv_value(nullptr);
    arena_.clear();
    release_parallel_storage();
  }

  // Release this document's storage immediately instead of retaining it for reuse.
  void reset() noexcept {
    root_ = sv_value(nullptr);
    release_parallel_storage();
    arena_.reset();
    std::string{}.swap(buffer_);
  }

  // Replace the underlying buffer content (reusing capacity) and clear arena.
  void assign_buffer(std::string_view json) {
    if (json.empty()) buffer_.clear();
    else buffer_.assign(json.data(), json.size());
    if (!buffer_.empty() && buffer_.capacity() < sizeof(std::string)) reserve_buffer(buffer_.size());
    clear();
  }

  // Clear the backing buffer contents while keeping capacity.
  // Useful when parsing from a read-only source (no string_views into buffer_).
  void clear_buffer() noexcept { buffer_.clear(); }

  // Ensure buffer capacity ahead of time (useful for benchmarks / repeated parsing).
  void reserve_buffer(std::size_t n) {
    // Views into an SSO string would dangle when the document is moved.
    if (n != 0) buffer_.reserve((std::max)(n, sizeof(std::string)));
  }

  document(const document&) = delete;
  document& operator=(const document&) = delete;

  document(document&& other) noexcept
    : arena_(std::move(other.arena_)), buffer_(std::move(other.buffer_)),
      root_(std::exchange(other.root_, sv_value(nullptr))),
      mt_parse_resources_(std::move(other.mt_parse_resources_)),
      mt_parse_backing_(std::move(other.mt_parse_backing_)),
      mt_parse_storage_size_(std::exchange(other.mt_parse_storage_size_, 0)) {}

  document& operator=(document&& other) noexcept {
    if (this == &other) return *this;
    clear(); // Destroy resources before their backing allocation.
    arena_ = std::move(other.arena_);
    buffer_ = std::move(other.buffer_);
    root_ = std::exchange(other.root_, sv_value(nullptr));
    mt_parse_resources_ = std::move(other.mt_parse_resources_);
    mt_parse_backing_ = std::move(other.mt_parse_backing_);
    mt_parse_storage_size_ = std::exchange(other.mt_parse_storage_size_, 0);
    return *this;
  }

  std::string_view buffer() const noexcept { return std::string_view(buffer_.data(), buffer_.size()); }
  const sv_value& root() const noexcept { return root_; }
  sv_value& root() noexcept { return root_; }

  chjson::pmr::arena_resource& arena() noexcept { return arena_; }
  const chjson::pmr::arena_resource& arena() const noexcept { return arena_; }

  std::pmr::memory_resource* resource() noexcept { return &arena_; }
  const std::pmr::memory_resource* resource() const noexcept { return &arena_; }

  document_memory_usage memory_usage() const noexcept {
    const auto [used, capacity] = arena_.storage_usage();
    return {used, capacity, buffer_.capacity(),
            mt_parse_backing_ ? mt_parse_storage_size_ : 0, mt_parse_resources_ ?
                sizeof(std::pmr::monotonic_buffer_resource) * mt_parse_resources_.get_deleter().count : 0};
  }

private:
  void release_parallel_storage() noexcept {
    mt_parse_resources_.reset();
    mt_parse_backing_.reset();
    mt_parse_storage_size_ = 0;
  }

  pmr::arena_resource arena_;
  std::string buffer_;
  sv_value root_;

  // Optional: multithreaded parse backing + per-thread resources.
  // When non-empty, parts of the DOM may be allocated out of these resources.
  struct mt_parse_resources_deleter {
    unsigned count{0};
    void operator()(std::pmr::monotonic_buffer_resource* p) const noexcept {
      if (!p) return;
      for (unsigned i = 0; i < count; ++i) {
        p[i].~monotonic_buffer_resource();
      }
      detail::chjson_deallocate(p, sizeof(std::pmr::monotonic_buffer_resource) * static_cast<std::size_t>(count),
                                alignof(std::pmr::monotonic_buffer_resource));
    }
  };

  std::unique_ptr<std::pmr::monotonic_buffer_resource, mt_parse_resources_deleter> mt_parse_resources_;
  detail::chjson_byte_ptr mt_parse_backing_{nullptr, detail::chjson_sized_byte_deleter{0}};
  // Parallel backing capacity, or the size of the root in the arena
  // for a flat parallel parse with no separate backing allocation.
  std::size_t mt_parse_storage_size_{0};

  friend document_parse_result parse_large(std::string_view json, parse_options opt);

  friend struct insitu_parser;
};

struct document_parse_result {
  document doc;
  error err;
};

namespace detail {
template<bool Object, bool Copy>
inline bool read_fixed_strings(std::string_view s, sv_value& root, pmr::arena_resource& arena) {
  const auto layout = inspect_fixed_strings<Object>(s);
  const auto count = layout.count;
  if (!count) return false;
  using slot = std::conditional_t<Object, sv_member, sv_value>;
  // Charge the comma to each entry. The last comma is replaced by
  // the closing bracket or brace, leaving just the opening byte.
  constexpr std::size_t overhead = Object ? 6 : 3;
  const auto bytes = Copy ? s.size() - 1 - count * overhead : 0;
  if (count > (std::numeric_limits<std::uint32_t>::max)() ||
      count > ((std::numeric_limits<std::size_t>::max)() - bytes) / sizeof(slot)) throw std::bad_alloc();
  // Usually a single block holds both the descriptors and owned bytes.
  // For large arrays whose original 64-byte estimate already fits the
  // descriptors, retain separate blocks so the allocator can reuse space
  // released while building the input.
  const auto table = count * sizeof(slot);
  const bool batch_copy = Copy && !Object && bytes >= 1024 * 1024 &&
                          layout.width + 3 >= 64 && bytes / 2 >= table;
  if (!arena.blocks()) arena.reserve_bytes(batch_copy ? table : table + bytes);
  const auto slots = static_cast<std::uint32_t>(count);
  if constexpr (Object) {
    root = sv_value::make_object(&arena);
    root.object_reserve(&arena, slots);
  } else {
    root = sv_value::make_array(&arena);
    root.array_reserve(&arena, slots);
  }
  if (batch_copy) {
    // The block following the descriptors normally doubles in size.
    // Fill it with whole strings and allocate the remaining payload once.
    const auto batch = (std::min)(count, (2 * table) / layout.width);
    const auto* p = s.data() + 2;
    for (std::size_t index = 0; index < count;) {
      const auto group = index == 0 ? batch : count - index;
      auto* dst = static_cast<char*>(arena.allocate(group * layout.width, alignof(char)));
      const auto end = index + group;
      for (; index < end; ++index) {
        std::memcpy(dst, p, layout.width);
        new (root.u.a.data + root.u.a.size++) sv_value(std::string_view(dst, layout.width));
        dst += layout.width;
        if (index + 1 < count) p += layout.width + 3;
      }
    }
    return true;
  }
  char* owned = bytes ? static_cast<char*>(arena.allocate(bytes, alignof(char))) : nullptr;
  auto keep = [&](std::string_view text) {
    if constexpr (Copy) {
      if (text.empty()) return std::string_view{};
      copy_token_bytes(owned, text.data(), text.size());
      text = std::string_view(owned, text.size());
      owned += text.size();
    }
    return text;
  };
  visit_fixed_strings<Object>(s, layout, [&](std::string_view key, std::string_view text) {
    if constexpr (Object) new (root.u.o.data + root.u.o.size++) sv_member{keep(key), sv_value(keep(text))};
    else new (root.u.a.data + root.u.a.size++) sv_value(keep(text));
  });
  return true;
}

// Keep the scalar entry points unchanged. Only root containers probe
// for fixed-width strings, before allocating their ordinary storage.
template<bool Object, bool Copy, class Parser>
inline bool try_fixed_strings(Parser& parser, sv_value& out, std::size_t depth) {
  if (depth != 1 || parser.i != 1 || parser.size < 1024 || parser.opt.max_depth < 2 ||
      parser.buf[1] != '"') return false;
  if (!read_fixed_strings<Object, Copy>(parser.s, out, parser.doc->arena())) return false;
  parser.i = parser.size;
  return true;
}

// count_literals already checked each token and delimiter through ']'.
inline void fill_literals(sv_value& out, const char* buf, std::size_t& i, std::uint32_t count) {
  auto* dst = out.u.a.data;
  const char* p = buf + i;
  for (std::uint32_t n = 0; n < count; ++n) {
    const char c = *p;
    if (c == 'f') {
      new (dst + n) sv_value(false);
      p += 6;
    } else {
      if (c == 't') new (dst + n) sv_value(true);
      else new (dst + n) sv_value(nullptr);
      p += 5;
    }
  }
  out.u.a.size = count;
  i = static_cast<std::size_t>(p - buf);
}

// Stop before a non-literal or an unusual delimiter. The ordinary loop
// handles whitespace, the final element, and any diagnostics.
inline void read_literal_prefix(sv_value& out, const char* buf, std::size_t size, std::size_t& i) {
  std::size_t pos = i;
  auto count = out.u.a.size;
  while (size - pos >= 6 && count < out.u.a.cap) {
    const auto* p = buf + pos;
    if (p[0] == 't' && std::memcmp(p, "true,", 5) == 0) {
      new (out.u.a.data + count++) sv_value(true);
      pos += 5;
    } else if (p[0] == 'f' && std::memcmp(p, "false,", 6) == 0) {
      new (out.u.a.data + count++) sv_value(false);
      pos += 6;
    } else if (p[0] == 'n' && std::memcmp(p, "null,", 5) == 0) {
      new (out.u.a.data + count++) sv_value(nullptr);
      pos += 5;
    } else {
      break;
    }
  }
  out.u.a.size = count;
  i = pos;
}

// Fill already-reserved slots directly for a run of comma-separated integers.
// Leave the first unsupported token untouched for the parser's normal policy.
inline bool read_integer_prefix(sv_value& array, const char* buf, std::size_t size, std::size_t& pos) {
  // Probe whole words on runs of long integers. A short token switches back
  // to the scalar loop until another long token makes word loads worthwhile.
  bool wide = size - pos >= 10 &&
              !swar_is_non_digit_fast(swar_load(buf + pos + (buf[pos] == '-')));
  auto index = array.u.a.size;
  const auto cap = array.u.a.cap;
  while (index < cap && size - pos >= 10) {
    const bool neg = buf[pos] == '-';
    const auto start = pos + static_cast<unsigned>(neg);
    auto p = start;
    const unsigned first = static_cast<unsigned>(buf[p++] - '0');
    if (first > 9) break;
    std::uint64_t magnitude = first;
    if (first != 0) {
      if (wide && !swar_is_non_digit_fast(swar_load(buf + start))) {
        magnitude = accumulate_eight_digits(swar_load(buf + start));
        p = start + 8;
      } else {
        wide = false;
        for (unsigned k = 0; k < 7; ++k) {
          const auto digit = static_cast<unsigned>(buf[p] - '0');
          if (digit > 9) break;
          magnitude = magnitude * 10 + digit;
          ++p;
        }
      }
      if (p - start == 8 && is_digit(buf[p])) {
        wide = true;

        if (size - p >= 8) {
          const auto next = swar_load(buf + p);
          if (!swar_is_non_digit_fast(next)) {
            magnitude = magnitude * 100000000u + accumulate_eight_digits(next);
            p += 8;
          }
        }
        // After two eight-digit groups, at most three more digits can
        // fit. Check the bound once, including a possible delimiter.
        if (p - start == 16 && size - p >= 4) {
          for (unsigned n = 0; n < 3; ++n) {
            const unsigned digit = static_cast<unsigned>(buf[p] - '0');
            if (digit > 9) break;
            magnitude = magnitude * 10 + digit;
            ++p;
          }
        } else {
          while (p < size && p - start < 19 && is_digit(buf[p]))
            magnitude = magnitude * 10 + static_cast<unsigned>(buf[p++] - '0');
        }
        if (p == size) break;
      }
    }
    const auto max = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)());
    if (magnitude > max) {
      if (!neg || magnitude != max + 1) break;
    }
    // Subtract before converting a negative magnitude so INT64_MIN
    // also stays in range. Zero needs no sign adjustment.
    const auto value = neg && magnitude ? -static_cast<std::int64_t>(magnitude - 1) - 1
                                        : static_cast<std::int64_t>(magnitude);
    const char delimiter = buf[p];
    if (delimiter != ',' && delimiter != ']') break;
    new (array.u.a.data + index++) sv_value(sv_value::integer(value));
    pos = p + 1;
    if (delimiter == ']') {
      array.u.a.size = index;
      return true;
    }
  }
  array.u.a.size = index;
  return false;
}

// Scan a decimal array element without accumulating an integer coefficient
// that will be discarded as soon as a fraction or exponent is found.
inline const char* scan_array_decimal(const char* first, const char* last) noexcept {
  const auto length = static_cast<std::size_t>(last - first);
  if (length < 3) return nullptr;
  auto pos = static_cast<std::size_t>(*first == '-');
  if (!is_digit(first[pos])) return nullptr;
  pos = first[pos] == '0' ? pos + 1 : scan_digits(first, length, pos);
  if (pos == length || (first[pos] != '.' && first[pos] != 'e' && first[pos] != 'E'))
    return nullptr;
  number_scan_result suffix;
  scan_float_suffix(first, length, pos, suffix);
  return suffix.ok ? first + suffix.end : nullptr;
}

inline const char* skip_array_number_space(const char* p, const char* last) noexcept {
  if (p == last || static_cast<unsigned char>(*p) > static_cast<unsigned char>(' ')) return p;
  std::size_t i = 0;
  skip_ws(p, static_cast<std::size_t>(last - p), i);
  return p + i;
}

template<class Parser>
inline error finish_root(Parser& parser) {
  error err;
  skip_ws(parser.buf, parser.size, parser.i);
  if (parser.opt.require_eof && parser.i != parser.size)
    parser.set_error(err, error_code::trailing_characters);
  return err;
}

// The grammar is already validated. A short coefficient with an exact decimal
// scale can be converted without rounding, including under directed rounding
// modes. Leave inexact fractions and large exponents to the configured backend.
inline double parse_root_double(std::string_view token) {
  static constexpr std::uint64_t powers_of_five[] = {
      1, 5, 25, 125, 625, 3125, 15625, 78125, 390625, 1953125, 9765625};
  if (std::numeric_limits<double>::radix != 2 || std::numeric_limits<double>::digits < 53 ||
      token.size() > 15) return parse_double(token);
  const bool negative = token.front() == '-';
  std::size_t pos = static_cast<std::size_t>(negative);
  std::uint64_t digits = 0;
  while (pos < token.size() && is_digit(token[pos]))
    digits = digits * 10 + static_cast<unsigned>(token[pos++] - '0');
  int scale = 0;
  if (pos < token.size() && token[pos] == '.') {
    const auto start = ++pos;
    while (pos < token.size() && is_digit(token[pos]))
      digits = digits * 10 + static_cast<unsigned>(token[pos++] - '0');
    scale = -static_cast<int>(pos - start);
  }
  if (pos < token.size()) {
    ++pos; // exponent marker
    const bool neg_exp = token[pos] == '-';
    if (neg_exp || token[pos] == '+') ++pos;
    if (token.size() - pos > 2) return parse_double(token);
    int exponent = 0;
    while (pos < token.size()) exponent = exponent * 10 + (token[pos++] - '0');
    scale += neg_exp ? -exponent : exponent;
  }
  if (digits == 0) return negative ? -0.0 : 0.0;
  if (scale < -10 || scale > 10) return parse_double(token);
  if (scale < 0) {
    const auto divisor = powers_of_five[-scale];
    if (digits % divisor != 0) return parse_double(token);
    digits /= divisor;
  } else {
    const auto factor = powers_of_five[scale];
    if (digits > (std::uint64_t{1} << 53) / factor) return parse_double(token);
    digits *= factor;
  }
  // Apply the remaining exact power of two after removing the factors of five.
  const double value = scale < 0 ? static_cast<double>(digits) / (1u << -scale)
                                 : static_cast<double>(digits) * (1u << scale);
  return negative ? -value : value;
}

// A complete short numeric or literal root needs no container dispatch.
// Each parser supplies its storage policy for validated text. Only the
// no-string parser eagerly converts floating-point roots.
template<bool HasStrings, class Parser, class KeepSpan>
inline error parse_root(Parser& parser, sv_value& root, KeepSpan keep_span) {
  error err;
  const auto s = parser.s;
  if (!s.empty() && s.size() <= max_short_number_bytes && parser.opt.max_depth != 0) {
    switch (s.front()) {
      case 'n':
        if (s != "null") break;
        root = sv_value(nullptr);
        parser.i = s.size();
        return err;
      case 't':
      case 'f': {
        const bool value = s.front() == 't';
        if (value ? s != "true" : s != "false") break;
        root = sv_value(value);
        parser.i = s.size();
        return err;
      }
      case '"':
        if constexpr (HasStrings) {
          // A plain quoted root can be retained directly. Escapes, UTF-8 and
          // trailing input use this parser's normal validation and decoding.
          if (s.size() >= 2 && s.back() == '"') {
            std::size_t end = 1;
            while (end < s.size() - 1 && !string_special_bytes[static_cast<unsigned char>(s[end])]) ++end;
            if (end == s.size() - 1) {
              root = sv_value(keep_span(s.substr(1, end - 1)));
              parser.i = s.size();
              return err;
            }
          }
          std::string_view text;
          if (!parser.parse_string(text, err)) {
            root = sv_value(nullptr);
            return err;
          }
          root = sv_value(text);
          return parser.i == s.size() ? err : finish_root(parser);
        }
        break;
      default:
        if (s.front() == '-' || is_digit(s.front())) {
          std::size_t end = 0;
          std::int64_t integer = 0;
          const auto kind = parse_short_number<true, !HasStrings>(s.data(), s.size(), end, integer);
          if (end != s.size() || kind == short_number_kind::invalid) break;
          if (kind == short_number_kind::integer) root = sv_value::integer(integer);
          else if constexpr (HasStrings) root = sv_value::number_token(keep_span(s));
          else {
            const auto value = kind == short_number_kind::inexact_fraction ? parse_double(s) : parse_root_double(s);
            root = sv_value::number_token_with_double(keep_span(s), value);
          }
          parser.i = end;
          return err;
        }
        break;
    }
  }

  skip_ws(parser.buf, parser.size, parser.i);
  root = parser.parse_value(0, err);
  return err ? err : finish_root(parser);
}

inline bool parse_u4_insitu(const char* buf, std::size_t size, std::size_t& i, std::uint32_t& out_cp);
inline void write_utf8_insitu(char* out, std::size_t& w, std::uint32_t cp);
inline constexpr auto decoded_escape = [] {
  std::array<char, 256> table{};
  table['"'] = '"'; table['\\'] = '\\'; table['/'] = '/';
  table['b'] = '\b'; table['f'] = '\f'; table['n'] = '\n'; table['r'] = '\r'; table['t'] = '\t';
  return table;
}();

template<bool InPlace, class Parser>
inline bool decode_escaped_string(Parser& parser, std::string_view& out, error& e,
                                  std::size_t quote_pos, std::size_t start) {
  // Keep the same validation order for borrowed input and writable spans.
  // Each escape shrinks, so in-place writes stay behind the unread bytes.
  const char* buf = parser.buf;
  const std::size_t size = parser.size;
  const std::size_t first_escape = parser.i;
  std::size_t saved = 0;
  std::size_t end_quote = std::numeric_limits<std::size_t>::max();
  {
    std::size_t scan = first_escape;
    while (scan < size) {
      scan = detail::scan_string_special(buf, size, scan);
      if (scan == size) break;
      const unsigned char uc = static_cast<unsigned char>(buf[scan]);
      if (uc >= 0x80) {
        if (!detail::consume_utf8_run(buf, size, scan)) {
          parser.set_error(e, error_code::invalid_string, scan);
          return false;
        }
        continue;
      }
      const char c = buf[scan++];
      if (c == '"') {
        end_quote = scan - 1;
        break;
      }
      if (c == '\\') {
        // Consume adjacent escapes together. Their backslashes already delimit
        // the runs, so there is no plain-text or UTF-8 span to scan between them.
        do {
          if (scan >= size) {
            parser.set_error(e, error_code::unexpected_eof, quote_pos);
            return false;
          }
          const char esc = buf[scan++];
          ++saved; // Each escape decodes to at least one byte less than its source.
          if (esc == 'u') {
            saved += 2;
            if (size - scan < 4) {
              parser.set_error(e, error_code::unexpected_eof, quote_pos);
              return false;
            }
            scan += 4;
            // Each complete Unicode escape saves at least three source bytes.
            // The decoding pass below validates the digits and surrogate pairs.
            while (size - scan >= 12 && buf[scan] == '\\' && buf[scan + 1] == 'u' &&
                   buf[scan + 6] == '\\' && buf[scan + 7] == 'u') {
              scan += 12;
              saved += 6;
            }
          }
          if (scan == size || buf[scan] != '\\') break;
          ++scan;
        } while (true);
        continue;
      }
      if (uc <= 0x1F) {
        parser.set_error(e, error_code::invalid_string, scan - 1);
        return false;
      }
    }
  }

  if (end_quote == std::numeric_limits<std::size_t>::max()) {
    parser.set_error(e, error_code::unexpected_eof, quote_pos);
    return false;
  }

  const std::size_t raw_len = end_quote - start;
  char* dst;
  std::size_t wpos = first_escape - start;
  if constexpr (InPlace) {
    dst = parser.buf + start;
  } else {
    dst = parser.doc->arena().allocate_chars(raw_len - saved);
    if (wpos) std::memcpy(dst, buf + start, wpos);
  }
  std::size_t rpos = first_escape;
  while (rpos < end_quote) {
    if (buf[rpos] != '\\') {
      const auto* next = static_cast<const char*>(std::memchr(buf + rpos, '\\', end_quote - rpos));
      const auto stop = next ? static_cast<std::size_t>(next - buf) : end_quote;
      if constexpr (InPlace) std::memmove(dst + wpos, buf + rpos, stop - rpos);
      else std::memcpy(dst + wpos, buf + rpos, stop - rpos);
      wpos += stop - rpos;
      rpos = stop;
      if (rpos == end_quote) break;
    }
    // The sizing pass established that this escape has its payload byte.
    const char esc = buf[rpos + 1];
    rpos += 2;
    const char simple = decoded_escape[static_cast<unsigned char>(esc)];
    if (simple) {
      dst[wpos++] = simple;
    } else if (esc == 'u') {
      std::uint32_t cp = 0;
      if (!detail::parse_u4_insitu(buf, size, rpos, cp)) {
        parser.set_error(e, error_code::invalid_unicode_escape, rpos);
        return false;
      }
      if (cp >= 0xD800u && cp <= 0xDBFFu) {
        if (size - rpos < 2 || buf[rpos] != '\\' || buf[rpos + 1] != 'u') {
          parser.set_error(e, error_code::invalid_utf16_surrogate, rpos);
          return false;
        }
        rpos += 2;
        std::uint32_t low = 0;
        if (!detail::parse_u4_insitu(buf, size, rpos, low)) {
          parser.set_error(e, error_code::invalid_unicode_escape, rpos);
          return false;
        }
        if (low < 0xDC00u || low > 0xDFFFu) {
          parser.set_error(e, error_code::invalid_utf16_surrogate, rpos);
          return false;
        }
        const std::uint32_t hi = cp - 0xD800u;
        const std::uint32_t lo = low - 0xDC00u;
        cp = 0x10000u + ((hi << 10) | lo);
      } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
        parser.set_error(e, error_code::invalid_utf16_surrogate, rpos);
        return false;
      }
      detail::write_utf8_insitu(dst, wpos, cp);
    } else {
      parser.set_error(e, error_code::invalid_escape, rpos - 1);
      return false;
    }
  }

  if constexpr (!InPlace) {
    // No other allocation occurs during decoding. Return any unused bytes
    // from short Unicode encodings back to the current arena block.
    assert(wpos <= raw_len - saved);
    parser.doc->arena().current_->used -= raw_len - saved - wpos;
  }
  out = std::string_view(dst, wpos);
  parser.i = end_quote + 1;
  return true;
}

} // namespace detail

// -----------------------------
// View + arena DOM (non-mutating, zero-copy for unescaped strings)
// -----------------------------

class view_document {
public:
  view_document() = default;

  // Reuse this document for another parse. Keeps arena blocks unless you call reset().
  void clear() noexcept {
    root_ = sv_value(nullptr);
    arena_.clear();
    source_ = std::string_view{};
  }

  void reset() noexcept {
    root_ = sv_value(nullptr);
    arena_.reset();
    source_ = std::string_view{};
  }

  std::string_view source() const noexcept { return source_; }
  const sv_value& root() const noexcept { return root_; }
  sv_value& root() noexcept { return root_; }

  chjson::pmr::arena_resource& arena() noexcept { return arena_; }
  const chjson::pmr::arena_resource& arena() const noexcept { return arena_; }

  std::pmr::memory_resource* resource() noexcept { return &arena_; }
  const std::pmr::memory_resource* resource() const noexcept { return &arena_; }

private:
  pmr::arena_resource arena_;
  std::string_view source_;
  sv_value root_;

  friend struct view_parser;
};

struct view_document_parse_result {
  view_document doc;
  error err;
};

struct view_parser {
  view_document* doc{nullptr};
  std::string_view s;
  const char* buf{nullptr};
  std::size_t size{0};
  std::size_t i{0};
  parse_options opt;

  error run_inplace(view_document& d, std::string_view json) {
    doc = &d;
    doc->clear();
    doc->source_ = json;
    s = json;
    buf = json.data();
    size = json.size();
    i = 0;

    return detail::parse_root<true>(*this, d.root_, [](std::string_view token) {
      return token;
    });
  }

  view_document_parse_result run(std::string_view json) {
    view_document_parse_result r;
    r.err = run_inplace(r.doc, json);
    return r;
  }

  // Error reporting must not enlarge the successful short-scalar path.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  void set_error(error& e, error_code code, std::size_t at = std::numeric_limits<std::size_t>::max()) {
    if (e) return;
    e.code = code;
    e.offset = (at == std::numeric_limits<std::size_t>::max()) ? i : at;
    detail::update_line_col(s, e.offset, e.line, e.column);
  }

  // Keep recursive dispatch out of object member loops.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  sv_value parse_value(std::size_t depth, error& e) {
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep);
      return nullptr;
    }
    if (i >= size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }

    const char c = buf[i];
    switch (c) {
      case 'n': return parse_literal("null", 4, sv_value(nullptr), e);
      case 't': return parse_literal("true", 4, sv_value(true), e);
      case 'f': return parse_literal("false", 5, sv_value(false), e);
      case '"': {
        std::string_view out;
        if (!parse_string(out, e)) return nullptr;
        return sv_value(out);
      }
      case '[':
        if (size - i >= 2 && buf[i + 1] == ']') {
          i += 2;
          return sv_value::make_array(doc->resource());
        }
        return parse_array(depth + 1, e);
      case '{':
        if (size - i >= 2 && buf[i + 1] == '}') {
          i += 2;
          return sv_value::make_object(doc->resource());
        }
        return parse_object(depth + 1, e);
      default: {
        if (c == '-' || (c >= '0' && c <= '9')) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/false)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (num.is_int) return sv_value::integer(num.i);
          return sv_value::number_token(std::string_view(buf + start, i - start));
        }
        set_error(e, error_code::invalid_value);
        return nullptr;
      }
    }
  }

  sv_value parse_literal(const char* lit, std::size_t len, sv_value v, error& e) {
    if (i + len > size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }
    if (std::memcmp(buf + i, lit, len) != 0) {
      set_error(e, error_code::invalid_value);
      return nullptr;
    }
    i += len;
    return v;
  }

  // Keep the string parser's register/stack requirements out of container loops.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  bool parse_string(std::string_view& out, error& e) {
    if (i >= size || buf[i] != '"') {
      set_error(e, error_code::invalid_string);
      return false;
    }
    const std::size_t quote_pos = i;
    ++i;
    const std::size_t start = i;

    while (i < size) {
      i = detail::scan_string_special(buf, size, i);
      if (i == size) break;
      const unsigned char uc = static_cast<unsigned char>(buf[i]);
      const char c = buf[i];
      if (c == '"') {
        out = std::string_view(buf + start, i - start);
        ++i;
        return true;
      }
      if (c == '\\') break;
      if (uc <= 0x1F) {
        set_error(e, error_code::invalid_string, i);
        return false;
      }
      if (uc >= 0x80) {
        if (!detail::consume_utf8_run(buf, size, i)) {
          set_error(e, error_code::invalid_string, i);
          return false;
        }
      } else {
        ++i;
      }
    }

    return parse_escaped_string(out, e, quote_pos, start);
  }

  bool parse_escaped_string(std::string_view& out, error& e,
                              std::size_t quote_pos, std::size_t start) {
    return detail::decode_escaped_string(*this, out, e, quote_pos, start);
  }

  sv_value parse_array(std::size_t depth, error& e) {
    ++i; // '['
    detail::skip_ws(buf, size, i);
    sv_value out;
    out.u.a = {};
    out.set_kind(sv_value::kind::array);

    if (detail::try_fixed_strings<false, false>(*this, out, depth)) return out;
    if (i < size && buf[i] == ']') {
      ++i;
      return out;
    }
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep, i);
      return nullptr;
    }

    auto* mr = doc->resource();
    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.a.cap) return;
      const auto next = out.u.a.cap ? detail::grow_capacity(out.u.a.cap, want) : (std::max)(detail::k_initial_container_capacity, want);
      out.u.a.data = detail::grow_storage(mr, out.u.a.data, out.u.a.size, out.u.a.cap, next, arena);
      out.u.a.cap = next;
    };

    auto is_num_start = [](char c) noexcept {
      return c == '-' || (c >= '0' && c <= '9');
    };

    // For top-level arrays that start with a number (e.g. the numbers payload),
    // reserve using remaining/20 without the old 2M cap to avoid realloc+memcpy
    // and monotonic arena waste. For other arrays, keep a conservative cap.
    if (depth <= 1) {
      bool literals = false;
      const std::size_t guess = detail::estimate_array_items(buf, size, i, &literals);
      if (guess >= 16) {
        constexpr std::size_t kCap = 2u * 1024u * 1024u;
        const bool starts_number = (i < size) && is_num_start(buf[i]);
        const std::size_t want_sz = starts_number ? guess : std::min<std::size_t>(guess, kCap);
        const std::uint32_t want = (want_sz > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
                                     ? std::numeric_limits<std::uint32_t>::max()
                                     : static_cast<std::uint32_t>(want_sz);
        reserve(want);
        if (literals && want == guess) {
          detail::fill_literals(out, buf, i, want);
          return out;
        }
      }
    } else {
      reserve(detail::k_initial_container_capacity);
    }


    // Fast path for number-only arrays (e.g. the numbers payload):
    // parse floats eagerly to avoid lazy conversion during sum.
    {
      if (out.u.a.cap >= 32 && detail::read_integer_prefix(out, buf, size, i)) return out;
      detail::skip_ws(buf, size, i);
      if (i < size && is_num_start(buf[i])) {
        while (true) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/true)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (out.u.a.size == out.u.a.cap) reserve(out.u.a.size + 1u);
          if (num.is_int) {
            new (out.u.a.data + out.u.a.size++) sv_value(sv_value::integer(num.i));
          } else {
            new (out.u.a.data + out.u.a.size++) sv_value(sv_value::number_token_with_double(std::string_view(buf + start, i - start), num.d));
          }

          if (i >= size) {
            set_error(e, error_code::unexpected_eof);
            return nullptr;
          }

          // Common case: no whitespace between token and delimiter.
          char c = buf[i];
          if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
            detail::skip_ws(buf, size, i);
            if (i >= size) {
              set_error(e, error_code::unexpected_eof);
              return nullptr;
            }
            c = buf[i];
          }

          if (c == ',') {
            ++i;
            if (i < size && is_num_start(buf[i])) continue;
            detail::skip_ws(buf, size, i);
            if (i < size && is_num_start(buf[i])) continue;
            break;
          }
          if (c == ']') {
            ++i;
            return out;
          }
          set_error(e, error_code::expected_comma_or_end, i);
          return nullptr;
        }
      }
    }

    if (out.u.a.cap >= 32 && i < size && detail::is_literal_start(buf[i]))
      detail::read_literal_prefix(out, buf, size, i);

    while (true) {
      detail::skip_ws(buf, size, i);
      sv_value elem = parse_value(depth, e);
      if (e) return nullptr;
      if (out.u.a.size == out.u.a.cap) reserve(out.u.a.size + 1u);
      out.u.a.data[out.u.a.size++] = elem;

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == ']') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == ']') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }

  sv_value parse_object(std::size_t depth, error& e) {
    ++i; // '{'
    detail::skip_ws(buf, size, i);
    sv_value out;
    out.u.o = {};
    out.set_kind(sv_value::kind::object);

    if (detail::try_fixed_strings<true, false>(*this, out, depth)) return out;
    if (i < size && buf[i] == '}') {
      ++i;
      return out;
    }

    auto* mr = doc->resource();
    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.o.cap) return;
      const auto next = out.u.o.cap ? detail::grow_capacity(out.u.o.cap, want) : (std::max)(detail::k_initial_container_capacity, want);
      out.u.o.data = detail::grow_storage(mr, out.u.o.data, out.u.o.size, out.u.o.cap, next, arena);
      out.u.o.cap = next;
    };

    // Many JSON objects are small and fixed-shape; reserving a few slots helps.
    (void)depth;
    reserve(detail::k_initial_container_capacity);


    while (true) {
      detail::skip_ws(buf, size, i);
      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      if (buf[i] != '"') {
        set_error(e, error_code::expected_key_string);
        return nullptr;
      }

      std::string_view key;
      if (!detail::short_object_key(buf, size, i, key) && !detail::parse_full_key(*this, key, e))
        return nullptr;

      detail::skip_ws(buf, size, i);
      // String-valued members need no recursive type dispatch. Keep the depth
      // check before taking this path so error precedence is unchanged.
      sv_value v;
      if (i < size && buf[i] == '"' && depth < opt.max_depth) {
        std::string_view text;
        if (!parse_string(text, e)) return nullptr;
        v = sv_value(text);
      } else {
        v = parse_value(depth, e);
        if (e) return nullptr;
      }
      if (out.u.o.size == out.u.o.cap) reserve(out.u.o.size + 1u);
      new (&out.u.o.data[out.u.o.size]) sv_member{key, std::move(v)};
      ++out.u.o.size;

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == '}') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == '}') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }
};

// -----------------------------
// Owning DOM parse from read-only input (document + arena)
// -----------------------------

// Parses from a read-only buffer but produces an owning `document`.
// Unlike the in-situ parser, this does not copy the entire JSON text.
// Instead, it copies only strings/keys/number tokens that must outlive the input.
struct owning_view_parser {
  document* doc{nullptr};
  std::string_view s;
  const char* buf{nullptr};
  std::size_t size{0};
  std::size_t i{0};
  parse_options opt;

  error run_inplace(document& d, std::string_view json) {
    doc = &d;
    doc->clear();
    s = json;
    buf = json.data();
    size = json.size();
    i = 0;

    return detail::parse_root<true>(*this, d.root(), [this](std::string_view token) {
      return copy_span(token.data(), token.size());
    });
  }

  document_parse_result run(std::string_view json) {
    document_parse_result r;
    r.err = run_inplace(r.doc, json);
    return r;
  }

  // Error reporting must not enlarge the successful short-scalar path.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  void set_error(error& e, error_code code, std::size_t at = std::numeric_limits<std::size_t>::max()) {
    if (e) return;
    e.code = code;
    e.offset = (at == std::numeric_limits<std::size_t>::max()) ? i : at;
    detail::update_line_col(s, e.offset, e.line, e.column);
  }

  std::string_view copy_span(const char* p, std::size_t n) {
    if (n == 0) return {};
    char* dst = doc->arena().allocate_chars(n);
    detail::copy_token_bytes(dst, p, n);
    return {dst, n};
  }

  sv_value parse_value(std::size_t depth, error& e) {
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep);
      return nullptr;
    }
    if (i >= size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }

    const char c = buf[i];
    switch (c) {
      case 'n': return parse_literal("null", 4, sv_value(nullptr), e);
      case 't': return parse_literal("true", 4, sv_value(true), e);
      case 'f': return parse_literal("false", 5, sv_value(false), e);
      case '"': {
        std::string_view out;
        if (!parse_string(out, e)) return nullptr;
        return sv_value(out);
      }
      case '[':
        if (size - i >= 2 && buf[i + 1] == ']') {
          i += 2;
          return sv_value::make_array(doc->resource());
        }
        return parse_array(depth + 1, e);
      case '{':
        if (size - i >= 2 && buf[i + 1] == '}') {
          i += 2;
          return sv_value::make_object(doc->resource());
        }
        return parse_object(depth + 1, e);
      default: {
        if (c == '-' || (c >= '0' && c <= '9')) {
          detail::number_value num;
          const std::size_t start = i;
          // Performance: avoid eager float parsing; store the raw token and parse lazily.
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/false)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (num.is_int) return sv_value::integer(num.i);
          const std::string_view tok = copy_span(buf + start, i - start);
          return sv_value::number_token(tok);
        }
        set_error(e, error_code::invalid_value);
        return nullptr;
      }
    }
  }

  sv_value parse_literal(const char* lit, std::size_t len, sv_value v, error& e) {
    if (i + len > size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }
    if (std::memcmp(buf + i, lit, len) != 0) {
      set_error(e, error_code::invalid_value);
      return nullptr;
    }
    i += len;
    return v;
  }

  // Keep the string parser's register/stack requirements out of container loops.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  bool parse_string(std::string_view& out, error& e) {
    if (i >= size || buf[i] != '"') {
      set_error(e, error_code::invalid_string);
      return false;
    }
    const std::size_t quote_pos = i;
    ++i;
    const std::size_t start = i;

    while (i < size) {
      i = detail::scan_string_special(buf, size, i);
      if (i == size) break;
      const unsigned char uc = static_cast<unsigned char>(buf[i]);
      const char c = buf[i];
      if (c == '"') {
        out = copy_span(buf + start, i - start);
        ++i;
        return true;
      }
      if (c == '\\') break;
      if (uc <= 0x1F) {
        set_error(e, error_code::invalid_string, i);
        return false;
      }
      if (uc >= 0x80) {
        if (!detail::consume_utf8_run(buf, size, i)) {
          set_error(e, error_code::invalid_string, i);
          return false;
        }
      } else {
        ++i;
      }
    }

    return parse_escaped_string(out, e, quote_pos, start);
  }

  bool parse_escaped_string(std::string_view& out, error& e,
                              std::size_t quote_pos, std::size_t start) {
    return detail::decode_escaped_string(*this, out, e, quote_pos, start);
  }

  sv_value parse_array(std::size_t depth, error& e) {
    ++i; // '['
    detail::skip_ws(buf, size, i);
    auto* mr = doc->resource();
    sv_value out = sv_value::make_array(mr);
    if (detail::try_fixed_strings<false, true>(*this, out, depth)) return out;
    if (i < size && buf[i] == ']') {
      ++i;
      return out;
    }
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep, i);
      return nullptr;
    }

    auto is_num_start = [](char c) noexcept {
      return c == '-' || (c >= '0' && c <= '9');
    };

    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.a.cap) return;
      const auto next = out.u.a.cap ? detail::grow_capacity(out.u.a.cap, want)
                                    : (std::max)(detail::k_initial_container_capacity, want);
      out.u.a.data = detail::grow_storage(mr, out.u.a.data, out.u.a.size, out.u.a.cap, next, arena);
      out.u.a.cap = next;
    };

    if (depth <= 1) {
      bool literals = false;
      const std::size_t guess = detail::estimate_array_items(buf, size, i, &literals);
      if (guess > 0) {
        constexpr std::size_t kCap = 2u * 1024u * 1024u;
        const bool starts_number = (i < size) && is_num_start(buf[i]);
        const std::size_t want_sz = starts_number ? guess : std::min<std::size_t>(guess, kCap);
        const std::uint32_t want = (want_sz > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
                                     ? std::numeric_limits<std::uint32_t>::max()
                                     : static_cast<std::uint32_t>(want_sz);
        reserve(want);
        if (literals && want == guess) {
          detail::fill_literals(out, buf, i, want);
          return out;
        }
      }
    } else {
      reserve(detail::k_initial_container_capacity);
    }


    // Fast path for number-only arrays (e.g. the numbers payload):
    // Preserve tokens while eagerly parsing floats so Parse+sum avoids lazy conversion.
    {
      if (out.u.a.cap >= 32 && detail::read_integer_prefix(out, buf, size, i)) return out;
      detail::skip_ws(buf, size, i);
      if (i < size && is_num_start(buf[i])) {
        while (true) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/true)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (num.is_int) {
            out.array_push_back(mr, sv_value::integer(num.i), arena);
          } else {
            out.array_push_back(mr, sv_value::number_token_with_double(copy_span(buf + start, i - start), num.d), arena);
          }

          if (i >= size) {
            set_error(e, error_code::unexpected_eof);
            return nullptr;
          }

          char c = buf[i];
          if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
            detail::skip_ws(buf, size, i);
            if (i >= size) {
              set_error(e, error_code::unexpected_eof);
              return nullptr;
            }
            c = buf[i];
          }

          if (c == ',') {
            ++i;
            if (i < size && is_num_start(buf[i])) continue;
            detail::skip_ws(buf, size, i);
            if (i < size && is_num_start(buf[i])) continue;
            break;
          }
          if (c == ']') {
            ++i;
            return out;
          }
          set_error(e, error_code::expected_comma_or_end, i);
          return nullptr;
        }
      }
    }

    if (out.u.a.cap >= 32 && i < size && detail::is_literal_start(buf[i]))
      detail::read_literal_prefix(out, buf, size, i);

    while (true) {
      detail::skip_ws(buf, size, i);
      sv_value elem = parse_value(depth, e);
      if (e) return nullptr;
      out.array_push_back(mr, std::move(elem), arena);

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == ']') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == ']') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }

  sv_value parse_object(std::size_t depth, error& e) {
    ++i; // '{'
    detail::skip_ws(buf, size, i);
    auto* mr = doc->resource();
    sv_value out = sv_value::make_object(mr);
    if (detail::try_fixed_strings<true, true>(*this, out, depth)) return out;
    if (i < size && buf[i] == '}') {
      ++i;
      return out;
    }
    (void)depth;
    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.o.cap) return;
      const auto next = out.u.o.cap ? detail::grow_capacity(out.u.o.cap, want)
                                    : (std::max)(detail::k_initial_container_capacity, want);
      out.u.o.data = detail::grow_storage(mr, out.u.o.data, out.u.o.size, out.u.o.cap, next, arena);
      out.u.o.cap = next;
    };
    reserve(detail::k_initial_container_capacity);


    while (true) {
      detail::skip_ws(buf, size, i);
      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      if (buf[i] != '"') {
        set_error(e, error_code::expected_key_string);
        return nullptr;
      }

      std::string_view key;
      if (detail::short_object_key(buf, size, i, key)) {
        key = copy_span(key.data(), key.size());
      } else if (!detail::parse_full_key(*this, key, e)) {
        return nullptr;
      }

      detail::skip_ws(buf, size, i);
      sv_value v;
      if (i < size && buf[i] == '"' && depth < opt.max_depth) {
        std::string_view text;
        if (!parse_string(text, e)) return nullptr;
        v = sv_value(text);
      } else {
        v = parse_value(depth, e);
        if (e) return nullptr;
      }
      out.object_emplace_back(mr, key, std::move(v), arena);

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == '}') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == '}') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }
};

// -----------------------------
// DOM parse fast path for inputs with no strings (no '"')
// -----------------------------
// This parser reads from a read-only buffer and eagerly parses numbers into
// doubles/ints. It is only used when the input contains no strings, so the
// resulting DOM does not require a backing buffer for string_view lifetimes.
struct no_string_parser {
  document* doc{nullptr};
  std::string_view s;
  const char* buf{nullptr};
  std::size_t size{0};
  std::size_t i{0};
  parse_options opt;

  char* backing{nullptr};

  void ensure_backing() {
    if (backing != nullptr) return;
    auto* mr = doc->resource();
    backing = static_cast<char*>(mr->allocate(size, alignof(char)));
    detail::copy_token_bytes(backing, buf, size);
  }

  std::string_view number_token_view(std::size_t start, std::size_t len) {
    // This parser does not keep `document.buffer_`, but we still want round-trip
    // dump() semantics for float tokens without doing per-token allocations.
    // Allocate + copy the full input into the arena once and create views into it.
    ensure_backing();
    return std::string_view(backing + start, len);
  }

  error run_inplace(document& d, std::string_view json) {
    doc = &d;
    doc->clear();
    doc->clear_buffer();
    s = json;
    buf = json.data();
    size = json.size();
    i = 0;
    backing = nullptr;

    return detail::parse_root<false>(*this, d.root(), [this](std::string_view token) {
      return number_token_view(0, token.size());
    });
  }

#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  void set_error(error& e, error_code code, std::size_t at = std::numeric_limits<std::size_t>::max()) {
    if (e) return;
    e.code = code;
    e.offset = (at == std::numeric_limits<std::size_t>::max()) ? i : at;
    detail::update_line_col(s, e.offset, e.line, e.column);
  }

  sv_value parse_value(std::size_t depth, error& e) {
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep);
      return nullptr;
    }
    if (i >= size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }

    const char c = buf[i];
    switch (c) {
      case 'n': return parse_literal("null", 4, sv_value(nullptr), e);
      case 't': return parse_literal("true", 4, sv_value(true), e);
      case 'f': return parse_literal("false", 5, sv_value(false), e);
      case '{': return parse_object(depth + 1, e);
      case '[': return parse_array(depth + 1, e);
      default: {
        if (c == '-' || (c >= '0' && c <= '9')) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/true)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (num.is_int) return sv_value::integer(num.i);
          const std::string_view tok = number_token_view(start, i - start);
          return sv_value::number_token_with_double(tok, num.d);
        }
        set_error(e, error_code::invalid_value);
        return nullptr;
      }
    }
  }

  sv_value parse_literal(const char* lit, std::size_t len, sv_value v, error& e) {
    if (i + len > size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }
    if (std::memcmp(buf + i, lit, len) != 0) {
      set_error(e, error_code::invalid_value);
      return nullptr;
    }
    i += len;
    return v;
  }

#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  bool read_decimal_prefix(sv_value& out) {
    const char* p = buf + i;
    const char* last = buf + size;
    auto index = out.u.a.size;
    while (index < out.u.a.cap) {
      const char* first = detail::skip_array_number_space(p, last);
      const char* end = detail::scan_array_decimal(first, last);
      if (!end) break;
      const char* delimiter = detail::skip_array_number_space(end, last);
      if (delimiter == last || (*delimiter != ',' && *delimiter != ']')) break;
      const auto start = static_cast<std::size_t>(first - buf);
      const auto length = static_cast<std::size_t>(end - first);
      double value;
      std::string_view token;
      if constexpr (detail::use_direct_strtod) {
        // The delimiter is in the private backing copy. Temporarily terminate
        // the token there to avoid copying it again into conversion scratch.
        token = number_token_view(start, length);
        auto& following = backing[start + length];
        const char saved = following;
        following = '\0';
        value = detail::strtod_c_locale(token.data());
        following = saved;
      } else {
        value = detail::parse_double(first, end);
        token = number_token_view(start, length);
      }
      new (out.u.a.data + index++) sv_value(sv_value::number_token_with_double(token, value));
      p = delimiter + 1;
      if (*delimiter == ']') {
        out.u.a.size = index;
        i = static_cast<std::size_t>(p - buf);
        return true;
      }
    }
    out.u.a.size = index;
    i = static_cast<std::size_t>(p - buf);
    return false;
  }

  sv_value parse_array(std::size_t depth, error& e) {
    ++i; // '['
    detail::skip_ws(buf, size, i);
    sv_value out;
    out.u.a = {};
    out.set_kind(sv_value::kind::array);

    if (i < size && buf[i] == ']') {
      ++i;
      return out;
    }
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep, i);
      return nullptr;
    }

    auto* mr = doc->resource();
    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.a.cap) return;
      const auto next = out.u.a.cap ? detail::grow_capacity(out.u.a.cap, want) : (std::max)(detail::k_initial_container_capacity, want);
      out.u.a.data = detail::grow_storage(mr, out.u.a.data, out.u.a.size, out.u.a.cap, next, arena);
      out.u.a.cap = next;
    };

    // Flat arrays can be sized exactly, including raw floating-point tokens.
    // This avoids interleaving token allocations with abandoned array buffers.
    if (depth <= 1) {
      const std::size_t remaining = (i < size) ? (size - i) : 0;
      // The 'e' in true/false resembles an exponent to the structural
      // scanner. Compact literal arrays need no backing for number tokens.
      const bool literals = remaining >= 1024u && detail::is_literal_start(buf[i]);
      const auto count = literals ? detail::count_literals(buf + i, buf + size) : 0;
      const auto flat = count ? detail::flat_array_info{count, false}
                              : remaining >= 1024u ? detail::inspect_flat_array(buf, size, i)
                                                   : detail::flat_array_info{};
      if (flat.items && flat.items <= (std::numeric_limits<std::uint32_t>::max)()) {
        const std::size_t tokens = flat.has_fp ? size : 0;
        if (flat.items > ((std::numeric_limits<std::size_t>::max)() - tokens) / sizeof(sv_value))
          throw std::bad_alloc();
        doc->arena().reserve_bytes(flat.items * sizeof(sv_value) + tokens);
        reserve(static_cast<std::uint32_t>(flat.items));
        if (count) {
          detail::fill_literals(out, buf, i, static_cast<std::uint32_t>(count));
          return out;
        }
        if (flat.has_fp && read_decimal_prefix(out)) return out;
      } else {
        if (literals) {
          constexpr std::size_t limit = CHJSON_PARSE_DOM_ARENA_RESERVE_MAX;
          arena->reserve_bytes(size > limit / 2 ? limit : size * 2);
        }
        const std::size_t guess = remaining / 20u;
        if (guess >= 16) reserve(static_cast<std::uint32_t>(std::min<std::size_t>(guess, 2u * 1024u * 1024u)));
      }
    } else {
      reserve(detail::k_initial_container_capacity);
    }


    auto is_num_start = [](char c) noexcept {
      return c == '-' || (c >= '0' && c <= '9');
    };

    // Fast path for number-heavy arrays (e.g. the numbers benchmark payload):
    // avoid calling parse_value() per element when the array contains only numbers.
    // If we encounter a non-number element, fall back to the generic loop.
    {
      if (out.u.a.cap >= 32 && detail::read_integer_prefix(out, buf, size, i)) return out;
      detail::skip_ws(buf, size, i);
      if (i < size && is_num_start(buf[i])) {
        while (true) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/true)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (out.u.a.size == out.u.a.cap) reserve(out.u.a.size + 1u);
          sv_value* dst = &out.u.a.data[out.u.a.size++];
          if (num.is_int) {
            new (dst) sv_value(sv_value::integer(num.i));
          } else {
            const std::string_view tok = number_token_view(start, i - start);
            new (dst) sv_value(sv_value::number_token_with_double(tok, num.d));
          }

          if (i >= size) {
            set_error(e, error_code::unexpected_eof);
            return nullptr;
          }

          // Common case for number payloads: no whitespace between token and delimiter.
          char c = buf[i];
          if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
            detail::skip_ws(buf, size, i);
            if (i >= size) {
              set_error(e, error_code::unexpected_eof);
              return nullptr;
            }
            c = buf[i];
          }

          if (c == ',') {
            ++i;
            // Common case: next token starts immediately.
            if (i < size && is_num_start(buf[i])) continue;
            detail::skip_ws(buf, size, i);
            if (i < size && is_num_start(buf[i])) continue;
            // Non-number element follows; fall back to the generic path for the rest.
            break;
          }
          if (c == ']') {
            ++i;
            return out;
          }
          set_error(e, error_code::expected_comma_or_end, i);
          return nullptr;
        }
      }
    }

    if (out.u.a.cap >= 32 && i < size && detail::is_literal_start(buf[i]))
      detail::read_literal_prefix(out, buf, size, i);

    while (true) {
      detail::skip_ws(buf, size, i);
      sv_value elem = parse_value(depth, e);
      if (e) return nullptr;
      if (out.u.a.size == out.u.a.cap) reserve(out.u.a.size + 1u);
      out.u.a.data[out.u.a.size++] = elem;

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == ']') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == ']') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }

  sv_value parse_object(std::size_t depth, error& e) {
    (void)depth;
    ++i; // '{'
    detail::skip_ws(buf, size, i);
    if (i >= size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }

    // In the no-string fast path, any non-empty object would necessarily contain
    // a quoted key, which would have disabled this parser. Therefore we only
    // accept empty objects here.
    if (buf[i] != '}') {
      set_error(e, error_code::expected_key_string);
      return nullptr;
    }
    ++i; // '}'
    sv_value out;
    out.u.o = {};
    out.set_kind(sv_value::kind::object);
    return out;
  }
};

inline view_document_parse_result parse_view(std::string_view json, parse_options opt = {}) try {
  view_parser p;
  p.opt = opt;
  return p.run(json);
} catch (const std::bad_alloc&) {
  view_document_parse_result result;
  result.err.code = error_code::out_of_memory;
  return result;
}

inline error parse_view_into(view_document& d, std::string_view json, parse_options opt = {}) try {
  view_parser p;
  p.opt = opt;
  return p.run_inplace(d, json);
} catch (const std::bad_alloc&) {
  d.clear();
  return {error_code::out_of_memory};
}

namespace detail {

inline bool parse_u4_insitu(const char* buf, std::size_t size, std::size_t& i, std::uint32_t& out_cp) {
  if (i + 4 > size) return false;
  std::uint32_t v = 0;
  if (!parse_u4_unsafe(buf + i, v)) return false;
  i += 4;
  out_cp = v;
  return true;
}

inline void write_utf8_insitu(char* out, std::size_t& w, std::uint32_t cp) {
  if (cp <= 0x7Fu) {
    out[w++] = static_cast<char>(cp);
  } else if (cp <= 0x7FFu) {
    out[w++] = static_cast<char>(0xC0u | (cp >> 6));
    out[w++] = static_cast<char>(0x80u | (cp & 0x3Fu));
  } else if (cp <= 0xFFFFu) {
    out[w++] = static_cast<char>(0xE0u | (cp >> 12));
    out[w++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out[w++] = static_cast<char>(0x80u | (cp & 0x3Fu));
  } else {
    out[w++] = static_cast<char>(0xF0u | (cp >> 18));
    out[w++] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
    out[w++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out[w++] = static_cast<char>(0x80u | (cp & 0x3Fu));
  }
}

} // namespace detail

struct insitu_parser {
  document* doc{nullptr};
  std::string_view s;
  char* buf{nullptr};
  std::size_t size{0};
  std::size_t i{0};
  parse_options opt;
  std::size_t line_scan_pos{0};
  std::size_t source_line{1};
  std::size_t source_column{1};

  // Consume original bytes before escape decoding overwrites them. Error positions
  // must refer to source newlines, not newlines introduced by decoding a string.
  void track_position_to(std::size_t pos) {
    while (line_scan_pos < pos) {
      const auto* newline = static_cast<const char*>(std::memchr(buf + line_scan_pos, '\n', pos - line_scan_pos));
      if (!newline) { source_column += pos - line_scan_pos; line_scan_pos = pos; break; }
      line_scan_pos = static_cast<std::size_t>(newline - buf) + 1;
      ++source_line;
      source_column = 1;
    }
  }

  error run_inplace(document& d) {
    doc = &d;
    buf = d.buffer_.empty() ? nullptr : &d.buffer_[0];
    size = d.buffer_.size();
    s = d.buffer();
    i = 0;
    line_scan_pos = 0;
    source_line = source_column = 1;

    return detail::parse_root<true>(*this, d.root_, [](std::string_view token) {
      return token;
    });
  }

  document_parse_result run() {
    document_parse_result r;
    r.doc = std::move(*doc);
    r.err = run_inplace(r.doc);
    return r;
  }

  // Keep source-position diagnostics out of the successful parsing path.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  void set_error(error& e, error_code code, std::size_t at = std::numeric_limits<std::size_t>::max()) {
    if (e) return;
    e.code = code;
    e.offset = (at == std::numeric_limits<std::size_t>::max()) ? i : at;
    if (e.offset < line_scan_pos) {
      // Unterminated strings report their opening quote. Position tracking may
      // already have advanced past it before decoding a newline escape. The
      // validated source prefix within a string contains no literal newlines.
      e.line = source_line;
      e.column = source_column - (line_scan_pos - e.offset);
      return;
    }
    track_position_to(e.offset);
    e.line = source_line;
    e.column = source_column;
  }

  sv_value parse_value(std::size_t depth, error& e) {
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep);
      return nullptr;
    }
    if (i >= size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }
    const char c = buf[i];
    switch (c) {
      case 'n': return parse_literal("null", 4, sv_value(nullptr), e);
      case 't': return parse_literal("true", 4, sv_value(true), e);
      case 'f': return parse_literal("false", 5, sv_value(false), e);
      case '"': {
        std::string_view out;
        if (!parse_string(out, e)) return nullptr;
        return sv_value(out);
      }
      case '[':
        if (size - i >= 2 && buf[i + 1] == ']') {
          i += 2;
          return sv_value::make_array(doc->resource());
        }
        return parse_array(depth + 1, e);
      case '{':
        if (size - i >= 2 && buf[i + 1] == '}') {
          i += 2;
          return sv_value::make_object(doc->resource());
        }
        return parse_object(depth + 1, e);
      default: {
        if (c == '-' || (c >= '0' && c <= '9')) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/false)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (num.is_int) return sv_value::integer(num.i);
          return sv_value::number_token(std::string_view(buf + start, i - start));
        }
        set_error(e, error_code::invalid_value);
        return nullptr;
      }
    }
  }

  sv_value parse_literal(const char* lit, std::size_t len, sv_value v, error& e) {
    if (i + len > size) {
      set_error(e, error_code::unexpected_eof);
      return nullptr;
    }
    if (std::memcmp(buf + i, lit, len) != 0) {
      set_error(e, error_code::invalid_value);
      return nullptr;
    }
    i += len;
    return v;
  }

  // Keep the string parser's register/stack requirements out of container loops.
#if defined(_MSC_VER)
  __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  bool parse_string(std::string_view& out, error& e) {
    if (i >= size || buf[i] != '"') {
      set_error(e, error_code::invalid_string);
      return false;
    }
    const std::size_t quote_pos = i;
    ++i;
    const std::size_t start = i;

    while (i < size) {
      i = detail::scan_string_special(buf, size, i);
      if (i == size) break;
      const unsigned char uc = static_cast<unsigned char>(buf[i]);
      const char c = buf[i];
      if (c == '"') {
        out = std::string_view(buf + start, i - start);
        ++i;
        return true;
      }
      if (c == '\\') break;
      if (uc <= 0x1F) {
        set_error(e, error_code::invalid_string, i);
        return false;
      }
      if (uc >= 0x80) {
        if (!detail::consume_utf8_run(buf, size, i)) {
          set_error(e, error_code::invalid_string, i);
          return false;
        }
      } else {
        ++i;
      }
    }

    return parse_escaped_string(out, e, quote_pos, start);
  }

  bool parse_escaped_string(std::string_view& out, error& e,
                              std::size_t quote_pos, std::size_t start) {
    // Escaped: decode in place, always shrinking.
    // Prefix [start, i) is already in-place; begin writing at the first escape.
    std::size_t rpos = i;
    std::size_t wpos = i;
    // Validated bytes inside a JSON string contain no source newlines.
    // Only the prefix before the opening quote needs a newline search.
    auto track_decoded_newline = [&] {
      if (line_scan_pos < quote_pos) track_position_to(quote_pos);
      source_column += rpos - line_scan_pos;
      line_scan_pos = rpos;
    };
    while (rpos < size) {
      const std::size_t stop = detail::scan_string_special(buf, size, rpos);
      if (stop != rpos) {
        std::memmove(buf + wpos, buf + rpos, stop - rpos);
        wpos += stop - rpos;
        rpos = stop;
        if (rpos == size) break;
      }
      const unsigned char uc = static_cast<unsigned char>(buf[rpos]);
      const char c = buf[rpos++];
      if (c == '"') {
        out = std::string_view(buf + start, wpos - start);
        i = rpos;
        return true;
      }
      if (c == '\\') {
        do {
          if (rpos >= size) {
            set_error(e, error_code::unexpected_eof, quote_pos);
            return false;
          }
          const char esc = buf[rpos++];
          switch (esc) {
            case '"': buf[wpos++] = '"'; break;
            case '\\': buf[wpos++] = '\\'; break;
            case '/': buf[wpos++] = '/'; break;
            case 'b': buf[wpos++] = '\b'; break;
            case 'f': buf[wpos++] = '\f'; break;
            case 'n': track_decoded_newline(); buf[wpos++] = '\n'; break;
            case 'r': buf[wpos++] = '\r'; break;
            case 't': buf[wpos++] = '\t'; break;
            case 'u': {
              std::uint32_t cp = 0;
              if (!detail::parse_u4_insitu(buf, size, rpos, cp)) {
                set_error(e, error_code::invalid_unicode_escape, rpos);
                return false;
              }
              if (cp >= 0xD800u && cp <= 0xDBFFu) {
                if (size - rpos < 2 || buf[rpos] != '\\' || buf[rpos + 1] != 'u') {
                  set_error(e, error_code::invalid_utf16_surrogate, rpos);
                  return false;
                }
                rpos += 2;
                std::uint32_t low = 0;
                if (!detail::parse_u4_insitu(buf, size, rpos, low)) {
                  set_error(e, error_code::invalid_unicode_escape, rpos);
                  return false;
                }
                if (low < 0xDC00u || low > 0xDFFFu) {
                  set_error(e, error_code::invalid_utf16_surrogate, rpos);
                  return false;
                }
                const std::uint32_t hi = cp - 0xD800u;
                const std::uint32_t lo = low - 0xDC00u;
                cp = 0x10000u + ((hi << 10) | lo);
              } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                set_error(e, error_code::invalid_utf16_surrogate, rpos);
                return false;
              }
              if (cp == 0x0Au) track_decoded_newline();
              detail::write_utf8_insitu(buf, wpos, cp);
              break;
            }
            default:
              set_error(e, error_code::invalid_escape, rpos - 1);
              return false;
          }
          if (rpos == size || buf[rpos] != '\\') break;
          ++rpos;
        } while (true);
        continue;
      }
      if (uc <= 0x1F) {
        set_error(e, error_code::invalid_string, rpos - 1);
        return false;
      }
      if (uc >= 0x80) {
        const std::size_t first = rpos - 1;
        std::size_t next = first;
        if (!detail::consume_utf8_run(buf, size, next)) {
          set_error(e, error_code::invalid_string, next);
          return false;
        }
        std::memmove(buf + wpos, buf + first, next - first);
        wpos += next - first;
        rpos = next;
      } else {
        buf[wpos++] = c;
      }
    }

    // Unterminated string.
    set_error(e, error_code::unexpected_eof, quote_pos);
    return false;
  }

  sv_value parse_array(std::size_t depth, error& e) {
    ++i; // '['
    detail::skip_ws(buf, size, i);
    sv_value out;
    out.u.a = {};
    out.set_kind(sv_value::kind::array);

    if (detail::try_fixed_strings<false, false>(*this, out, depth)) return out;
    if (i < size && buf[i] == ']') {
      ++i;
      return out;
    }
    if (depth >= opt.max_depth) {
      set_error(e, error_code::nesting_too_deep, i);
      return nullptr;
    }

    auto* mr = doc->resource();
    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.a.cap) return;
      const auto next = out.u.a.cap ? detail::grow_capacity(out.u.a.cap, want) : (std::max)(detail::k_initial_container_capacity, want);
      out.u.a.data = detail::grow_storage(mr, out.u.a.data, out.u.a.size, out.u.a.cap, next, arena);
      out.u.a.cap = next;
    };

    auto is_num_start = [](char c) noexcept {
      return c == '-' || (c >= '0' && c <= '9');
    };

    // For top-level arrays that start with a number, reserve using remaining/20
    // without the old 2M cap to avoid realloc+memcpy and monotonic arena waste.
    // For other arrays, keep a conservative cap.
    if (depth <= 1) {
      bool literals = false;
      const std::size_t guess = detail::estimate_array_items(buf, size, i, &literals);
      if (guess >= 16) {
        constexpr std::size_t kCap = 2u * 1024u * 1024u;
        const bool starts_number = (i < size) && is_num_start(buf[i]);
        const std::size_t want_sz = starts_number ? guess : std::min<std::size_t>(guess, kCap);
        const std::uint32_t want = (want_sz > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
                                     ? std::numeric_limits<std::uint32_t>::max()
                                     : static_cast<std::uint32_t>(want_sz);
        reserve(want);
        if (literals && want == guess) {
          detail::fill_literals(out, buf, i, want);
          return out;
        }
      }
    } else {
      reserve(detail::k_initial_container_capacity);
    }


    // Fast path for number-only arrays (e.g. the numbers payload):
    // parse floats eagerly to avoid lazy conversion during sum.
    {
      if (out.u.a.cap >= 32 && detail::read_integer_prefix(out, buf, size, i)) return out;
      detail::skip_ws(buf, size, i);
      if (i < size && is_num_start(buf[i])) {
        while (true) {
          detail::number_value num;
          const std::size_t start = i;
          if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/true)) {
            set_error(e, error_code::invalid_number, start);
            return nullptr;
          }
          if (out.u.a.size == out.u.a.cap) reserve(out.u.a.size + 1u);
          if (num.is_int) {
            new (out.u.a.data + out.u.a.size++) sv_value(sv_value::integer(num.i));
          } else {
            new (out.u.a.data + out.u.a.size++) sv_value(sv_value::number_token_with_double(std::string_view(buf + start, i - start), num.d));
          }

          if (i >= size) {
            set_error(e, error_code::unexpected_eof);
            return nullptr;
          }

          char c = buf[i];
          if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
            detail::skip_ws(buf, size, i);
            if (i >= size) {
              set_error(e, error_code::unexpected_eof);
              return nullptr;
            }
            c = buf[i];
          }

          if (c == ',') {
            ++i;
            if (i < size && is_num_start(buf[i])) continue;
            detail::skip_ws(buf, size, i);
            if (i < size && is_num_start(buf[i])) continue;
            break;
          }
          if (c == ']') {
            ++i;
            return out;
          }
          set_error(e, error_code::expected_comma_or_end, i);
          return nullptr;
        }
      }
    }

    if (out.u.a.cap >= 32 && i < size && detail::is_literal_start(buf[i]))
      detail::read_literal_prefix(out, buf, size, i);

    while (true) {
      detail::skip_ws(buf, size, i);
      sv_value elem = parse_value(depth, e);
      if (e) return nullptr;
      if (out.u.a.size == out.u.a.cap) reserve(out.u.a.size + 1u);
      out.u.a.data[out.u.a.size++] = elem;

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == ']') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == ']') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }

  sv_value parse_object(std::size_t depth, error& e) {
    ++i; // '{'
    detail::skip_ws(buf, size, i);
    sv_value out;
    out.u.o = {};
    out.set_kind(sv_value::kind::object);

    auto* mr = doc->resource();
    // The document arena is already known by type here, so container growth can
    // use it directly instead of recovering it from the pmr resource with an
    // RTTI probe (which most small containers would pay without ever growing).
    auto* arena = &doc->arena();
    if (detail::try_fixed_strings<true, false>(*this, out, depth)) return out;
    if (i < size && buf[i] == '}') {
      ++i;
      return out;
    }
    auto reserve = [&](std::uint32_t want) {
      if (want <= out.u.o.cap) return;
      const auto next = out.u.o.cap ? detail::grow_capacity(out.u.o.cap, want) : (std::max)(detail::k_initial_container_capacity, want);
      out.u.o.data = detail::grow_storage(mr, out.u.o.data, out.u.o.size, out.u.o.cap, next, arena);
      out.u.o.cap = next;
    };

    // Many JSON objects are small and fixed-shape; reserving a few slots helps.
    (void)depth;
    reserve(detail::k_initial_container_capacity);


    while (true) {
      detail::skip_ws(buf, size, i);
      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }
      if (buf[i] != '"') {
        set_error(e, error_code::expected_key_string);
        return nullptr;
      }

      std::string_view key;
      if (!detail::short_object_key(buf, size, i, key) && !detail::parse_full_key(*this, key, e))
        return nullptr;

      detail::skip_ws(buf, size, i);
      sv_value v = parse_value(depth, e);
      if (e) return nullptr;
      if (out.u.o.size == out.u.o.cap) reserve(out.u.o.size + 1u);
      new (&out.u.o.data[out.u.o.size]) sv_member{key, std::move(v)};
      ++out.u.o.size;

      if (i >= size) {
        set_error(e, error_code::unexpected_eof);
        return nullptr;
      }

      char c = buf[i];
      if (c == ',') {
        ++i;
        continue;
      }
      if (c == '}') {
        ++i;
        return out;
      }

      if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
        detail::skip_ws(buf, size, i);
        if (i >= size) {
          set_error(e, error_code::unexpected_eof);
          return nullptr;
        }
        c = buf[i++];
        if (c == ',') continue;
        if (c == '}') return out;
        set_error(e, error_code::expected_comma_or_end, i - 1);
        return nullptr;
      }

      set_error(e, error_code::expected_comma_or_end, i);
      return nullptr;
    }
  }
};

inline document_parse_result parse_in_situ(std::string json, parse_options opt = {}) try {
  document d(std::move(json));

  insitu_parser p;
  p.doc = &d;
  p.opt = opt;
  return p.run();
} catch (const std::bad_alloc&) {
  document_parse_result result;
  result.err.code = error_code::out_of_memory;
  return result;
}

// Parse into an existing document, reusing its arena blocks and string capacity.
// This avoids repeated allocations in tight loops.
inline error parse_in_situ_into(document& d, std::string_view json, parse_options opt = {}) try {
  d.assign_buffer(json);
  insitu_parser p;
  p.opt = opt;
  return p.run_inplace(d);
} catch (const std::bad_alloc&) {
  d.clear();
  return {error_code::out_of_memory};
}

// Forward declaration for parse_many_into (defined later in this header).
inline document_parse_result parse(std::string_view json, parse_options opt = {});

// Parse many independent JSON texts in parallel.
//
// This is a throughput helper for workloads like "parse N documents".
// It does not change single-document parsing semantics.
inline void parse_many_into(document_parse_result* out, const std::string_view* inputs, std::size_t count, parse_many_options options = {}) {
  if (!out || !inputs || count == 0) return;
  auto parse_range = [&](std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end; ++i) out[i] = parse(inputs[i], options.opt);
  };
  // Very small batches can finish on the caller before a worker would start.
  // Bound both the amount of parsing and the work spent making this decision.
  if (count == 1) {
    parse_range(0, 1);
    return;
  }
  if (count <= 128) {
    std::size_t budget = 1024;
    std::size_t i = 0;
    for (; i < count && inputs[i].size() <= budget; ++i) budget -= inputs[i].size();
    if (i == count) {
      parse_range(0, count);
      return;
    }
  }
  detail::parallel_for_chunks(count, detail::effective_threads(options.max_threads), parse_range);
}

// -----------------------------
// Owning DOM parse API (read-only input, no full input memcpy)
// -----------------------------

// Parse from a read-only buffer into an owning `document`, without copying the full input.
// Strings/keys are copied into the arena.
// For non-integer numbers, we copy the raw number token into the arena and parse to double lazily
// on first access via as_double()/as_double_unchecked().
inline error parse_owning_view_into(document& d, std::string_view json, parse_options opt = {}) try {
  owning_view_parser p;
  p.opt = opt;
  return p.run_inplace(d, json);
} catch (const std::bad_alloc&) {
  d.clear();
  return {error_code::out_of_memory};
}

inline document_parse_result parse_owning_view(std::string_view json, parse_options opt = {}) try {
  owning_view_parser p;
  p.opt = opt;
  return p.run(json);
} catch (const std::bad_alloc&) {
  document_parse_result result;
  result.err.code = error_code::out_of_memory;
  return result;
}

inline document parse_owning_view_or_throw(std::string_view json, parse_options opt = {}) {
  auto r = parse_owning_view(json, opt);
  if (r.err) throw std::runtime_error("chjson: parse_owning_view failed");
  return std::move(r.doc);
}

// -----------------------------
// Primary DOM parse API (owning document)
// -----------------------------

namespace detail {

// Each range excludes its separating comma. Count first so workers can place
// values directly in disjoint final slots, preserving order without a merge.
template<bool Terminated>
inline bool parse_numeric_range(std::string_view src, std::size_t pos, std::size_t end,
                                sv_value* dst, std::size_t count) {
  std::size_t converted = 0;
  {
    const char* const begin = src.data();
    const char* const last = begin + end;
    const char* p = begin + pos;
    for (; converted < count; ++converted) {
      const char* first = skip_array_number_space(p, last);
      const char* next = scan_array_decimal(first, last);
      if (!next) break;
      const char* delimiter = skip_array_number_space(next, last);
      if (delimiter != last && *delimiter != ',') break;
      const double value = Terminated && use_direct_strtod
          ? strtod_c_locale(first) : parse_double(first, next);
      new (dst + converted) sv_value(sv_value::number_token_with_double(
          std::string_view(first, static_cast<std::size_t>(next - first)), value));
      if (delimiter == last) return converted + 1 == count;
      p = delimiter + 1;
    }
    pos = static_cast<std::size_t>(p - begin);
  }
  for (std::size_t j = converted; j < count; ++j) {
    skip_ws(src.data(), end, pos);
    if (pos == end) return false;
    number_value num;
    const std::size_t start = pos;
    if (!parse_number(src.data(), end, pos, num, /*parse_fp=*/true)) return false;
    new (dst + j) sv_value(num.is_int ? sv_value::integer(num.i)
        : sv_value::number_token_with_double(src.substr(start, pos - start), num.d));
    skip_ws(src.data(), end, pos);
    if (pos == end) return j + 1 == count;
    if (src[pos++] != ',') return false;
  }
  return false;
}

// With Terminated set, src is the complete view of a live std::string, so
// strtod can stop on the checked delimiter in the document's backing storage.
template<bool Terminated = false>
inline bool parse_backed_numeric_array(document& doc, std::string_view src, std::size_t first,
                                       std::size_t close, unsigned threads) {
  struct chunk {
    std::size_t begin, end, offset, count;
    bool valid;
  };
  chunk single;
  internal_array<chunk> storage(threads > 1 ? threads : 0);
  chunk* chunks = threads > 1 ? storage.get() : &single;
  const std::size_t width = (close - first) / threads;
  unsigned used = 0;
  std::size_t begin = first;
  std::size_t total = 0;
  for (unsigned t = 1; t <= threads; ++t) {
    const auto target = first + width * t;
    if (t < threads && target < begin) continue; // A long token crossed several splits.
    std::size_t end = close;
    if (t < threads) {
      const auto comma = src.find(',', target);
      if (comma < close) end = comma;
    }
    const auto count = 1 + count_byte(src.data() + begin, end - begin, ',');
    if (count > (std::numeric_limits<std::uint32_t>::max)() - total) throw std::bad_alloc();
    chunks[used++] = {begin, end, total, count, false};
    total += count;
    if (end == close) break;
    begin = end + 1;
  }

  auto root = sv_value::make_array(doc.resource());
  root.array_reserve(doc.resource(), static_cast<std::uint32_t>(total));
  auto parse_chunk = [&](unsigned t) {
    auto& c = chunks[t];
    c.valid = parse_numeric_range<Terminated>(src, c.begin, c.end, root.u.a.data + c.offset, c.count);
  };
  if (used == 1) {
    parse_chunk(0);
  } else {
    // Per-call workers inherit the caller's floating-point environment and
    // release their resources when the parse finishes. Join before fallback.
    std::vector<std::future<void>> tasks;
    tasks.reserve(used);
    for (unsigned t = 0; t < used; ++t)
      tasks.emplace_back(std::async(std::launch::async, parse_chunk, t));
    for (auto& task : tasks) task.get();
  }
  for (unsigned t = 0; t < used; ++t) if (!chunks[t].valid) return false;
  root.u.a.size = static_cast<std::uint32_t>(total);
  doc.root() = root;
  return true;
}

} // namespace detail

// Parses JSON into an owning `document` (arena-backed DOM) and returns it.
// This replaces the old `value`-tree parse as the default for high throughput.
inline document_parse_result parse_large(std::string_view json, parse_options opt) try {
  auto estimate_arena_reserve = [json](std::size_t json_bytes, bool no_strings, bool mt_backing = false) noexcept -> std::size_t {
    // For parse(dom), most strings/number tokens are views into the internal buffer,
    // so the arena is dominated by array/object storage.
    //
    // However, the no-string fast path does not keep a backing buffer, so it
    // materializes more into the arena (especially number-heavy arrays). Use a
    // larger multiplier to avoid many growth allocations.
    constexpr std::size_t min_reserve = 1024u;
    constexpr std::size_t max_reserve = static_cast<std::size_t>(CHJSON_PARSE_DOM_ARENA_RESERVE_MAX);

    if (json_bytes < 1024u) return 0;
    std::size_t first = 0;
    detail::skip_ws(json, first);
    // Scalar roots do not need container storage, regardless of input length.
    if (first == json.size() || (json[first] != '[' && json[first] != '{')) return 0;
    if (!mt_backing && json[first] == '[') {
      std::size_t item = first + 1;
      detail::skip_ws(json, item);
      // Flat numeric and literal roots size their storage in parse_array.
      // Defer the no-string estimate until we know whether the root is nested.
      if (item < json.size() && (json[item] == '-' || detail::is_digit(json[item]))) return 0;
      if (json.size() - item >= 1024u && detail::is_literal_start(json[item]) &&
          (no_strings || detail::count_literals(json.data() + item, json.data() + json.size()))) return 0;
    }
    if (!no_strings && !mt_backing) {
      if (json[first] == '[') {
        ++first;
        detail::skip_ws(json, first);
        if (first < json.size() && json[first] == '"') {
          const auto items = detail::estimate_array_items(json.data(), json.size(), first);
          if (items < json_bytes / 128u)
            return (std::min)(max_reserve, (std::max)(min_reserve, items * sizeof(sv_value)));
        }
      }
    }


    const std::size_t mult = no_strings ? 2u : 3u;
    std::size_t guess = json_bytes;
    if (guess > (std::numeric_limits<std::size_t>::max)() / mult) {
      guess = max_reserve;
    } else {
      guess *= mult;
    }

    if (guess < min_reserve) guess = min_reserve;
    if (guess > max_reserve) guess = max_reserve;
    return guess;
  };

  document_parse_result r;

  // Fast path: if the input contains no strings (no '"'), we don't need to keep
  // a backing buffer for string_view lifetimes. Parsing from the read-only input
  // avoids a full memcpy. However, for float-heavy, number-dense inputs, the
  // no-string parser must materialize raw number tokens into the arena (no
  // backing buffer), which can be slower than keeping a single backing buffer
  // and storing token views into it.
  if (CHJSON_PARSE_DOM_NO_STRING_FASTPATH && json.size() != 0 &&
      std::memchr(json.data(), '"', json.size()) == nullptr) {
    // Heuristic: for float-heavy no-string inputs above a modest size, prefer
    // keeping a backing buffer so number tokens can be views into that single
    // copy (instead of per-token arena materialization).
    constexpr std::size_t kFpBackedMinBytes = 16u * 1024u * 1024u;
    bool prefer_backing_buffer = false;
    if (json.size() >= kFpBackedMinBytes && opt.max_depth >= 2 && opt.require_eof) {
      constexpr std::size_t probe = 4096;
      prefer_backing_buffer = std::memchr(json.data(), '.', probe) ||
                              std::memchr(json.data(), 'e', probe) ||
                              std::memchr(json.data(), 'E', probe);
    }
    if (!prefer_backing_buffer) {
      r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), /*no_strings=*/true));
      no_string_parser p;
      p.opt = opt;
      r.err = p.run_inplace(r.doc, json);
      return r;
    }

    // For float-heavy no-string inputs where we keep a backing buffer, additionally
    // parse top-level numbers-only arrays with a dedicated fast path.
    {
      const unsigned threads = detail::effective_threads(0);
      std::size_t top_i = 0;
      detail::skip_ws(json, top_i);
      if (top_i < json.size() && json[top_i] == '[') {
        // Prepare document backing buffer.
        r.doc.reserve_buffer(json.size());
        r.doc.root() = sv_value(nullptr);
        r.doc.arena().clear();
        r.doc.buffer_.assign(json.data(), json.size());
        const std::string_view src = r.doc.buffer();
        auto set_err_abs = [&](error_code code, std::size_t abs_off) {
          r.err.code = code;
          r.err.offset = abs_off;
          detail::update_line_col(src, abs_off, r.err.line, r.err.column);
        };

        // Find closing bracket and validate trailing text if required.
        std::size_t inner_begin = top_i + 1;
        detail::skip_ws(src, inner_begin);
        std::size_t close_pos = src.size();
        // Scan backwards to find the top-level ']'. (No strings in this mode.)
        {
          std::size_t j = src.size();
          while (j > inner_begin) {
            const char c = src[j - 1];
            if (!detail::is_ws(c)) {
              if (c != ']') {
                set_err_abs(error_code::unexpected_eof, src.size());
                return r;
              }
              close_pos = j - 1;
              break;
            }
            --j;
          }
          if (close_pos == src.size()) {
            set_err_abs(error_code::unexpected_eof, src.size());
            return r;
          }
        }
        std::size_t after = close_pos + 1;
        detail::skip_ws(src, after);
        if (opt.require_eof && after != src.size()) {
          set_err_abs(error_code::trailing_characters, after);
          return r;
        }

        // Empty array.
        if (inner_begin >= close_pos) {
          sv_value root = sv_value::make_array(r.doc.resource());
          r.doc.root() = root;
          r.err = {};
          return r;
        }

        if (src[inner_begin] == '-' || detail::is_digit(src[inner_begin])) {
          const unsigned workers = json.size() >= 32u * 1024u * 1024u ? threads : 1u;
          if (detail::parse_backed_numeric_array<true>(r.doc, src, inner_begin, close_pos, workers)) return r;
        }

        // A mixed or malformed array uses the ordinary parser and its diagnostics.
        r.doc.arena().clear();
        r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), false));
        insitu_parser parser;
        parser.opt = opt;
        r.err = parser.run_inplace(r.doc);
        return r;
      }
    }

    // Other roots still need a stable backing for their numeric tokens.
    r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), false));
    r.err = parse_in_situ_into(r.doc, json, opt);
    return r;
  }

  // Default MT parse path (top-level array/object) that avoids allocator locks:
  // - Copy input into the final document buffer.
  // - Scan top-level element/member spans.
  // - For nested containers, split a backing buffer into worker slices.
  // - Decode escaped strings inside each worker's disjoint input spans.
  // - Write results into preallocated root storage (no deep-copy).
  {
    const unsigned threads = detail::effective_threads(0);
    if (threads > 1 && opt.max_depth > 0 && json.size() >= static_cast<std::size_t>(CHJSON_PARSE_MT_MIN_BYTES)) {
      std::size_t top_i = 0;
      detail::skip_ws(json, top_i);
      const char top = (top_i < json.size()) ? json[top_i] : '\0';

      if (top == '[' || top == '{') {
        // Prepare document for in-situ parse without resetting MT buffers.
        r.doc.reserve_buffer(json.size());
        r.doc.root() = sv_value(nullptr);
        r.doc.arena().clear();
        r.doc.buffer_.assign(json.data(), json.size());

        char* const bytes = r.doc.buffer_.data();
        const auto src = r.doc.buffer();
        const char* in = src.data();
        const std::size_t nbytes = src.size();

        const std::size_t min_avg = static_cast<std::size_t>(CHJSON_PARSE_MT_MIN_AVG_SPAN_BYTES);
        const std::size_t max_spans_for_avg = (min_avg == 0) ? (std::numeric_limits<std::size_t>::max)()
                         : (std::max<std::size_t>(1u, nbytes / min_avg));

        auto set_err_abs = [&](error_code code, std::size_t abs_off) {
          r.err.code = code;
          r.err.offset = abs_off;
          detail::update_line_col(src, abs_off, r.err.line, r.err.column);
        };

        auto trim_ws_span = [&](std::size_t& b, std::size_t& e) {
          while (b < e && detail::is_ws(src[b])) ++b;
          while (e > b && detail::is_ws(src[e - 1])) --e;
        };

        // Collect spans for top-level elements/members.
        std::vector<std::pair<std::size_t, std::size_t>> spans;
        spans.reserve(128);

        const std::size_t open = top_i;
        std::size_t first = open + 1;
        detail::skip_ws(json, first);
        if (first >= json.size()) {
          set_err_abs(error_code::unexpected_eof, json.size());
          return r;
        }

        const char close_ch = (top == '[') ? ']' : '}';

        // Scan the document buffer directly so span offsets and views agree.
        std::size_t cur = first;
        bool in_str = false;
        int depth = 1;
        bool closed = false;
        std::size_t close_pos = std::numeric_limits<std::size_t>::max();
        bool mt_abort = false;
        // A container starts with four slots. With at most four logical
        // entries across the span no container grows, so count only their
        // initial buffers. Otherwise bound growth using all logical entries.
        std::size_t slots = 0, containers = 0, max_slots = 0;
        auto record_span = [&](std::size_t begin, std::size_t end) {
          spans.emplace_back(begin, end);
          max_slots = (std::max)(max_slots, slots <= 4 ? containers : slots);
          slots = containers = 0;
        };

        std::size_t pos = first;
        while (pos < nbytes && !closed && !mt_abort) {
          if (in_str) {
            // Fast-skip string content by jumping to the next '"' using memchr.
            // Only take a small slow-path when we see an escaped quote.
            const char* p = in + pos;
            const char* endp = in + nbytes;
            while (true) {
              const char* q = nullptr;
#if CHJSON_PARSE_MT_SCAN_WORD
              if (endp - p >= 8) {
                const auto quotes = detail::swar_eq_fast(detail::swar_load(p), '"');
                if (quotes) q = p + detail::swar_first_byte(quotes);
              }
#endif
              if (!q) {
                q = static_cast<const char*>(std::memchr(p, '"', static_cast<std::size_t>(endp - p)));
              }
              if (!q) {
                set_err_abs(error_code::unexpected_eof, nbytes);
                return r;
              }
              const std::size_t qpos = static_cast<std::size_t>(q - in);

              // Count consecutive backslashes immediately preceding the quote.
              std::size_t bs = 0;
              std::size_t k = qpos;
              while (k > 0 && k > open && in[k - 1] == '\\') {
                ++bs;
                --k;
              }

              pos = qpos + 1;
              if ((bs & 1u) == 0u) {
                in_str = false;
                break;
              }

              // Escaped quote: continue scanning from after it.
              p = in + pos;
              if (p >= endp) {
                set_err_abs(error_code::unexpected_eof, nbytes);
                return r;
              }
            }
            continue;
          }

          // Not in string: SWAR-skip blocks with no special characters.
#if CHJSON_PARSE_MT_SCAN_WORD
          if (nbytes - pos >= 8) {
            const std::uint64_t v = detail::swar_load(in + pos);

            const std::uint64_t any = detail::swar_eq_fast(v, '"') | detail::swar_eq_fast(v, '[') |
                                      detail::swar_eq_fast(v, ']') | detail::swar_eq_fast(v, '{') |
                                      detail::swar_eq_fast(v, '}') | detail::swar_eq_fast(v, ',');
            if (any == 0ull) {
              pos += 8;
              continue;
            }

            // Slow path within this 8-byte block: handle only interesting bytes.
            for (int off = 0; off < 8; ++off) {
              const std::size_t i2 = pos + static_cast<std::size_t>(off);
              const char c = in[i2];

              if (c == '"') {
                in_str = true;
                pos = i2 + 1;
                break;
              }

              if (c == '[' || c == '{') {
                ++containers;
                ++slots;
                ++depth;
                continue;
              }
              if (c == ']' || c == '}') {
                --depth;
                if (depth == 0 && c == close_ch) {
                  std::size_t b = cur;
                  std::size_t e = i2;
                  trim_ws_span(b, e);
                  if (b == e) {
                    set_err_abs(top == '[' ? error_code::invalid_value : error_code::expected_key_string, b);
                    return r;
                  }
                  record_span(b, e);
                  close_pos = i2;
                  closed = true;
                  pos = i2 + 1;
                  break;
                }
                continue;
              }

              if (c == ',' && depth > 1) ++slots;
              if (c == ',' && depth == 1) {
                std::size_t b = cur;
                std::size_t e = i2;
                trim_ws_span(b, e);
                if (b == e) {
                  set_err_abs(top == '[' ? error_code::invalid_value : error_code::expected_key_string, b);
                  return r;
                }
                record_span(b, e);
                if (spans.size() > max_spans_for_avg) {
                  // MT thresholds are now impossible (avg_span would be < min_avg).
                  // Stop scanning early and fall back to single-thread parse.
                  mt_abort = true;
                  pos = i2 + 1;
                  break;
                }
                cur = i2 + 1;
                continue;
              }
            }

            if (mt_abort) break;

            // If we didn't break out (still not in_str and not closed), advance past the block.
            if (!in_str && !closed) pos += 8;
            continue;
          }
#endif

          // Scalar tail / fallback.
          const char c = in[pos];
          if (c == '"') {
            in_str = true;
            ++pos;
            continue;
          }

          if (c == '[' || c == '{') {
            ++containers;
            ++slots;
            ++depth;
            ++pos;
            continue;
          }
          if (c == ']' || c == '}') {
            --depth;
            if (depth == 0 && c == close_ch) {
              std::size_t b = cur;
              std::size_t e = pos;
              trim_ws_span(b, e);
              if (b == e) {
                set_err_abs(top == '[' ? error_code::invalid_value : error_code::expected_key_string, b);
                return r;
              }
              record_span(b, e);
              close_pos = pos;
              closed = true;
            }
            ++pos;
            continue;
          }

          if (c == ',' && depth > 1) ++slots;
          if (c == ',' && depth == 1) {
            std::size_t b = cur;
            std::size_t e = pos;
            trim_ws_span(b, e);
            if (b == e) {
              set_err_abs(top == '[' ? error_code::invalid_value : error_code::expected_key_string, b);
              return r;
            }
            record_span(b, e);
            if (spans.size() > max_spans_for_avg) {
              mt_abort = true;
              ++pos;
              break;
            }
            cur = pos + 1;
            ++pos;
            continue;
          }

          ++pos;
        }

        if (mt_abort) {
          // MT thresholds are impossible: parse in-situ on the already-copied buffer.
          r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), /*no_strings=*/false));
          insitu_parser p;
          p.opt = opt;
          r.err = p.run_inplace(r.doc);
          return r;
        }

        if (!closed) {
          set_err_abs(error_code::unexpected_eof, src.size());
          return r;
        }

        // Validate trailing characters if required.
        std::size_t end = close_pos + 1;
        detail::skip_ws(src, end);
        if (opt.require_eof && end != src.size()) {
          set_err_abs(error_code::trailing_characters, end);
          return r;
        }

        // Heuristic: only parallelize if there is enough work.
        // MT parse has fixed overheads (task launch, alloc/init), so keep it conservative.
        const std::size_t spans_count = spans.size();
        const std::size_t total_bytes = src.size();
        const std::size_t avg_span = (spans_count == 0) ? 0 : (total_bytes / spans_count);
        if (spans_count != 0 && spans_count <= (std::numeric_limits<std::uint32_t>::max)() &&
            spans_count >= static_cast<std::size_t>(CHJSON_PARSE_MT_MIN_SPANS) &&
            avg_span >= static_cast<std::size_t>(CHJSON_PARSE_MT_MIN_AVG_SPAN_BYTES)) {
        unsigned used = threads;
        if (used > static_cast<unsigned>(spans_count)) used = static_cast<unsigned>(spans_count);

        // Lock-free-ish MT parse: threads only allocate from pre-sized per-thread slices.
        // No heap fallback inside worker threads.
        constexpr unsigned k_max_mt_retries = 2;
        for (unsigned attempt = 0; attempt < k_max_mt_retries; ++attempt) {
          // Flat spans decode entirely inside the document buffer.
          if (max_slots != 0) {
            // Allocate one backing buffer and split it into per-thread slices.
            // The input-based budget caps the nested container estimate.
            std::size_t total = estimate_arena_reserve(src.size(), /*no_strings=*/false, /*mt_backing=*/true);
            if (attempt != 0) total *= 2;
            const std::size_t per = total / used;
            const std::size_t align = alignof(std::max_align_t);
            // Round down so alignment padding cannot push a capped allocation
            // beyond CHJSON_TLS_PARSE_MT_BACKING_MAX and defeat reuse every time.
            std::size_t slice = (std::max)(align, (per / align) * align);
            // The sum of all geometric capacities for a container is bounded
            // by five slots per element (growth changes from 2x to 1.5x).
            // Six member-sized slots also cover alignment between allocations.
            // Up to 1024 slots, growth doubles from four. All capacities
            // combined cost at most four slots per element (including an
            // initial four for an empty container), plus alignment.
            const auto bytes_per_slot = max_slots <= 1024
                ? 4 * sizeof(sv_member) + alignof(sv_member) - 1 : 6 * sizeof(sv_member);
            const auto items = 1 + (spans_count - 1) / used;
            const auto budget_per_item = slice / items;
            if (attempt == 0 && max_slots <= budget_per_item / bytes_per_slot) {
              const auto bound = items * max_slots * bytes_per_slot;
              // Large slices on a coarser boundary touch fewer partial pages.
              // The original per-worker budget still caps the rounded size.
              constexpr std::size_t granularity = 16u * 1024u;
              const auto quantum = bound >= 4 * granularity ? (std::max)(align, granularity) : align;
              const auto padding = (quantum - bound % quantum) % quantum;
              slice = (std::max)(align, bound + (std::min)(padding, slice - bound));
            }
            const std::size_t backing = slice * static_cast<std::size_t>(used);

            // Reuse MT backing/resources if possible to avoid per-parse allocations.
            if (!r.doc.mt_parse_backing_ || r.doc.mt_parse_storage_size_ < backing) {
              r.doc.mt_parse_backing_.reset();
              r.doc.mt_parse_backing_ = detail::chjson_byte_ptr(static_cast<std::byte*>(detail::chjson_allocate(backing, alignof(std::max_align_t))),
                                                               detail::chjson_sized_byte_deleter{backing});
              r.doc.mt_parse_storage_size_ = backing;
            }

            unsigned res_cap = 0;
            if (r.doc.mt_parse_resources_) res_cap = r.doc.mt_parse_resources_.get_deleter().count;
            if (res_cap < used) {
              auto* raw = static_cast<std::pmr::monotonic_buffer_resource*>(
                  detail::chjson_allocate(sizeof(std::pmr::monotonic_buffer_resource) * static_cast<std::size_t>(used),
                                          alignof(std::pmr::monotonic_buffer_resource)));
              for (unsigned t = 0; t < used; ++t)
                new (raw + t) std::pmr::monotonic_buffer_resource(std::pmr::null_memory_resource());
              r.doc.mt_parse_resources_ = decltype(r.doc.mt_parse_resources_)(raw, document::mt_parse_resources_deleter{used});
              res_cap = used;
            }

            auto* res = r.doc.mt_parse_resources_.get();
            for (unsigned t = 0; t < used; ++t) {
              void* base = r.doc.mt_parse_backing_.get() + static_cast<std::size_t>(t) * slice;
              // Reset by rebuilding with a fresh initial buffer.
              res[t].~monotonic_buffer_resource();
              new (res + t) std::pmr::monotonic_buffer_resource(base, slice, std::pmr::null_memory_resource());
            }
          }

          // Root container storage lives in the document arena (single-thread allocate).
          // Publish size only after successful parse to avoid exposing partially-initialized slots.
          if (top == '[') {
            sv_value root = sv_value::make_array(r.doc.resource());
            root.array_reserve(r.doc.resource(), static_cast<std::uint32_t>(spans_count));
            root.u.a.size = 0;
            r.doc.root() = root;
          } else {
            sv_value root = sv_value::make_object(r.doc.resource());
            root.object_reserve(r.doc.resource(), static_cast<std::uint32_t>(spans_count));
            root.u.o.size = 0;
            r.doc.root() = root;
          }

          sv_value* array_out = nullptr;
          sv_member* object_out = nullptr;
          if (top == '[') {
            array_out = r.doc.root().u.a.data;
          } else {
            object_out = r.doc.root().u.o.data;
          }

        // Workers own disjoint spans of the private copy. Only nested
        // containers require storage outside those spans.
        struct span_parser {
          std::pmr::memory_resource* mr{nullptr};
          std::string_view s;
          char* buf{nullptr};
          std::size_t size{0};
          std::size_t i{0};
          parse_options opt;

          void set_error(error& e, error_code code, std::size_t at = std::numeric_limits<std::size_t>::max()) {
            if (e) return;
            e.code = code;
            e.offset = (at == std::numeric_limits<std::size_t>::max()) ? i : at;
            detail::update_line_col(s, e.offset, e.line, e.column);
          }

          sv_value parse_literal(const char* lit, std::size_t len, sv_value v, error& e) {
            if (i + len > size) {
              set_error(e, error_code::unexpected_eof);
              return nullptr;
            }
            if (std::memcmp(buf + i, lit, len) != 0) {
              set_error(e, error_code::invalid_value);
              return nullptr;
            }
            i += len;
            return v;
          }

          bool parse_string(std::string_view& out, error& e) {
            if (i >= size || buf[i] != '"') {
              set_error(e, error_code::invalid_string);
              return false;
            }
            const std::size_t quote_pos = i;
            ++i;
            const std::size_t start = i;

            // Fast scan for unescaped strings.
            while (i < size) {
              i = detail::scan_string_special(buf, size, i);
              if (i == size) break;
              const unsigned char uc = static_cast<unsigned char>(buf[i]);
              const char c = buf[i];
              if (c == '"') {
                out = std::string_view(buf + start, i - start);
                ++i;
                return true;
              }
              if (c == '\\') break;
              if (uc <= 0x1F) {
                set_error(e, error_code::invalid_string, i);
                return false;
              }
              if (uc >= 0x80) {
                if (!detail::consume_utf8_run(buf, size, i)) {
                  set_error(e, error_code::invalid_string, i);
                  return false;
                }
              } else {
                ++i;
              }
            }

            return parse_escaped_string(out, e, quote_pos, start);
          }

          bool parse_escaped_string(std::string_view& out, error& e,
                                      std::size_t quote_pos, std::size_t start) {
            return detail::decode_escaped_string<true>(*this, out, e, quote_pos, start);
          }

          sv_value parse_value(std::size_t depth, error& e) {
            if (depth >= opt.max_depth) {
              set_error(e, error_code::nesting_too_deep);
              return nullptr;
            }
            if (i >= size) {
              set_error(e, error_code::unexpected_eof);
              return nullptr;
            }

            const char c = buf[i];
            switch (c) {
              case 'n': return parse_literal("null", 4, sv_value(nullptr), e);
              case 't': return parse_literal("true", 4, sv_value(true), e);
              case 'f': return parse_literal("false", 5, sv_value(false), e);
              case '"': {
                std::string_view out;
                if (!parse_string(out, e)) return nullptr;
                return sv_value(out);
              }
              case '[': return parse_array(depth + 1, e);
              case '{': return parse_object(depth + 1, e);
              default: {
                if (c == '-' || (c >= '0' && c <= '9')) {
                  detail::number_value num;
                  const std::size_t start = i;
                  if (!detail::parse_number(buf, size, i, num, /*parse_fp=*/false)) {
                    set_error(e, error_code::invalid_number, start);
                    return nullptr;
                  }
                  if (num.is_int) return sv_value::integer(num.i);
                  return sv_value::number_token(std::string_view(buf + start, i - start));
                }
                set_error(e, error_code::invalid_value);
                return nullptr;
              }
            }
          }

          sv_value parse_array(std::size_t depth, error& e) {
            ++i; // '['
            detail::skip_ws(buf, size, i);
            sv_value out = sv_value::make_array(mr);

            if (i < size && buf[i] == ']') {
              ++i;
              return out;
            }
            if (depth >= opt.max_depth) {
              set_error(e, error_code::nesting_too_deep, i);
              return nullptr;
            }

            // Conservative reserve.
            out.array_reserve(mr, 4u);

            while (true) {
              detail::skip_ws(buf, size, i);
              sv_value elem = parse_value(depth, e);
              if (e) return nullptr;
              out.array_push_back(mr, std::move(elem));

              if (i >= size) {
                set_error(e, error_code::unexpected_eof);
                return nullptr;
              }

              char c = buf[i];
              if (c == ',') {
                ++i;
                continue;
              }
              if (c == ']') {
                ++i;
                return out;
              }

              if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
                detail::skip_ws(buf, size, i);
                if (i >= size) {
                  set_error(e, error_code::unexpected_eof);
                  return nullptr;
                }
                c = buf[i++];
                if (c == ',') continue;
                if (c == ']') return out;
                set_error(e, error_code::expected_comma_or_end, i - 1);
                return nullptr;
              }

              set_error(e, error_code::expected_comma_or_end, i);
              return nullptr;
            }
          }

          sv_value parse_object(std::size_t depth, error& e) {
            ++i; // '{'
            detail::skip_ws(buf, size, i);
            sv_value out = sv_value::make_object(mr);
            (void)depth;
            out.object_reserve(mr, 4u);

            if (i < size && buf[i] == '}') {
              ++i;
              return out;
            }

            while (true) {
              detail::skip_ws(buf, size, i);
              if (i >= size) {
                set_error(e, error_code::unexpected_eof);
                return nullptr;
              }
              if (buf[i] != '"') {
                set_error(e, error_code::expected_key_string);
                return nullptr;
              }

              std::string_view key;
              if (!detail::short_object_key(buf, size, i, key) && !detail::parse_full_key(*this, key, e))
                return nullptr;

              detail::skip_ws(buf, size, i);
              sv_value v = parse_value(depth, e);
              if (e) return nullptr;
              out.object_emplace_back(mr, key, std::move(v));

              if (i >= size) {
                set_error(e, error_code::unexpected_eof);
                return nullptr;
              }

              char c = buf[i];
              if (c == ',') {
                ++i;
                continue;
              }
              if (c == '}') {
                ++i;
                return out;
              }

              if (static_cast<unsigned char>(c) <= static_cast<unsigned char>(' ')) {
                detail::skip_ws(buf, size, i);
                if (i >= size) {
                  set_error(e, error_code::unexpected_eof);
                  return nullptr;
                }
                c = buf[i++];
                if (c == ',') continue;
                if (c == '}') return out;
                set_error(e, error_code::expected_comma_or_end, i - 1);
                return nullptr;
              }

              set_error(e, error_code::expected_comma_or_end, i);
              return nullptr;
            }
          }
        };

        detail::internal_array<error> errs(used);
        detail::internal_array<std::size_t> err_abs(used);
        static_assert(std::is_trivially_destructible_v<sv_value> &&
                      std::is_trivially_destructible_v<sv_member>);
        for (unsigned t = 0; t < used; ++t) {
          errs[t] = {};
          err_abs[t] = std::numeric_limits<std::size_t>::max();
        }

        const std::size_t n = spans.size();
        const std::size_t base = n / used;
        const std::size_t rem = n % used;
        detail::internal_array<std::future<void>> tasks(used);
        detail::future_join_guard<decltype(tasks)> join{tasks, used};
        std::size_t begin = 0;
        for (unsigned t = 0; t < used; ++t) {
          const std::size_t len = base + (t < rem ? 1u : 0u);
          const std::size_t end = begin + len;
          tasks[t] = detail::mt_pool().submit([&, t, begin, end]() {
            span_parser p;
            p.mr = max_slots ? r.doc.mt_parse_resources_.get() + t : std::pmr::null_memory_resource();
            p.opt = opt;

            try {
              for (std::size_t idx = begin; idx < end; ++idx) {
                const auto [b, e] = spans[idx];
                const std::string_view slice(src.data() + b, e - b);
                p.s = slice;
                p.buf = bytes + b;
                p.size = slice.size();
                p.i = 0;

                error err;
                detail::skip_ws(p.buf, p.size, p.i);
                if (top == '[') {
                  // element is inside the outer array => depth=1
                  sv_value v = p.parse_value(1, err);
                  if (err) {
                    errs[t] = err;
                    err_abs[t] = b + err.offset;
                    return;
                  }
                  detail::skip_ws(p.buf, p.size, p.i);
                  if (p.i != p.size) {
                    errs[t].code = error_code::expected_comma_or_end;
                    errs[t].offset = p.i;
                    err_abs[t] = b + p.i;
                    return;
                  }
                  // Write into preallocated root storage.
                  new (array_out + idx) sv_value(std::move(v));
                } else {
                  // member: parse key ':' value
                  if (p.i >= p.size || p.buf[p.i] != '"') {
                    errs[t].code = error_code::expected_key_string;
                    errs[t].offset = p.i;
                    err_abs[t] = b + p.i;
                    return;
                  }
                  std::string_view key;
                  if (!p.parse_string(key, err)) {
                    errs[t] = err;
                    err_abs[t] = b + err.offset;
                    return;
                  }

                  if (p.i >= p.size) {
                    errs[t].code = error_code::unexpected_eof;
                    errs[t].offset = p.i;
                    err_abs[t] = b + p.i;
                    return;
                  }
                  if (p.buf[p.i] != ':') {
                    if (static_cast<unsigned char>(p.buf[p.i]) <= static_cast<unsigned char>(' ')) {
                      detail::skip_ws(p.buf, p.size, p.i);
                      if (p.i >= p.size) {
                        errs[t].code = error_code::unexpected_eof;
                        errs[t].offset = p.i;
                        err_abs[t] = b + p.i;
                        return;
                      }
                    }
                    if (p.buf[p.i] != ':') {
                      errs[t].code = error_code::expected_colon;
                      errs[t].offset = p.i;
                      err_abs[t] = b + p.i;
                      return;
                    }
                  }
                  ++p.i;
                  detail::skip_ws(p.buf, p.size, p.i);
                  sv_value v = p.parse_value(1, err);
                  if (err) {
                    errs[t] = err;
                    err_abs[t] = b + err.offset;
                    return;
                  }
                  detail::skip_ws(p.buf, p.size, p.i);
                  if (p.i != p.size) {
                    errs[t].code = error_code::expected_comma_or_end;
                    errs[t].offset = p.i;
                    err_abs[t] = b + p.i;
                    return;
                  }
                  new (object_out + idx) sv_member{key, std::move(v)};
                }
              }
            } catch (const std::bad_alloc&) {
              errs[t].code = error_code::out_of_memory;
              errs[t].offset = 0;
              err_abs[t] = 0;
              return;
            } catch (...) {
              errs[t].code = error_code::out_of_memory;
              errs[t].offset = 0;
              err_abs[t] = 0;
              return;
            }
          });
          begin = end;
        }

        for (unsigned t = 0; t < used; ++t) tasks[t].get();

        // Report earliest error.
        std::size_t best_off = std::numeric_limits<std::size_t>::max();
        error best_err;
        for (unsigned t = 0; t < used; ++t) {
          if (errs[t] && err_abs[t] < best_off) {
            best_off = err_abs[t];
            best_err = errs[t];
          }
        }
        if (best_off != std::numeric_limits<std::size_t>::max()) {
          // All workers have joined. Restore source bytes before retrying,
          // falling back to serial parsing, or computing line and column.
          detail::copy_token_bytes(bytes, json.data(), json.size());
          if (best_err.code == error_code::out_of_memory && attempt + 1 < k_max_mt_retries) {
            // No partially built slot owns resources; all workers are joined.
            r.doc.root() = sv_value(nullptr);
            r.doc.arena().clear();
            continue;
          }
          if (best_err.code == error_code::out_of_memory) {
            // A fixed worker slice can fill even when the system has memory.
            // Reparse serially with the growable arena after releasing slices.
            r.doc.clear();
            r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), false));
            insitu_parser parser;
            parser.opt = opt;
            r.err = parser.run_inplace(r.doc);
            return r;
          }
          set_err_abs(best_err.code, best_off);
          return r;
        }

        if (!max_slots) {
          // A flat parallel root is the only live allocation in the arena.
          r.doc.arena().release_unused_blocks();
          if (!r.doc.mt_parse_backing_) r.doc.mt_parse_storage_size_ = r.doc.arena().bytes_used();
        }
        if (top == '[') {
          r.doc.root().u.a.size = static_cast<std::uint32_t>(spans_count);
        } else {
          r.doc.root().u.o.size = static_cast<std::uint32_t>(spans_count);
        }

        r.err = {};
        return r;
        }
      }

        // The scan already found the boundaries of these strings and
        // checked trailing input. The root needs one descriptor per span.
        if (top == '[' && !max_slots && spans_count && opt.max_depth > 1 &&
            spans_count <= (std::numeric_limits<std::uint32_t>::max)() &&
            std::all_of(spans.begin(), spans.end(), [&](const auto& span) { return in[span.first] == '"'; })) {
          insitu_parser p;
          p.opt = opt;
          p.doc = &r.doc;
          p.buf = bytes;
          p.s = src;
          p.size = nbytes;
          sv_value root = sv_value::make_array(r.doc.resource());
          root.array_reserve(r.doc.resource(), static_cast<std::uint32_t>(spans_count));
          for (const auto& span : spans) {
            p.i = span.first;
            std::string_view text;
            if (!p.parse_string(text, r.err)) return r;
            if (p.i != span.second) {
              detail::skip_ws(bytes, nbytes, p.i);
              p.set_error(r.err, error_code::expected_comma_or_end);
              return r;
            }
            new (root.u.a.data + root.u.a.size++) sv_value(text);
          }
          r.doc.root() = root;
          return r;
        }
        // In-place keys and values need no arena space. The root is
        // the only allocation for a flat object and can grow in place.
        if (top == '{' && !max_slots && spans_count <= 1024) {
          const auto capacity = detail::grow_capacity(detail::k_initial_container_capacity,
                                                      static_cast<std::uint32_t>(spans_count));
          constexpr std::size_t limit = CHJSON_PARSE_DOM_ARENA_RESERVE_MAX;
          r.doc.arena().reserve_bytes((std::min)(limit, capacity * sizeof(sv_member)));
        } else {
          r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), false));
        }
        insitu_parser p;
        p.opt = opt;
        r.err = p.run_inplace(r.doc);
        return r;
      }
    }
  }

  // Let a validated string root reserve its exact storage before the
  // ordinary single-thread parser applies the general arena estimate.
  r.doc.reserve_buffer(json.size());
  r.doc.assign_buffer(json);
  insitu_parser parser;
  parser.opt = opt;
  const auto input = r.doc.buffer();
  if (input.size() >= 1024 && opt.max_depth > 1 && input[1] == '"') {
    if (input[0] == '[' && detail::read_fixed_strings<false, false>(input, r.doc.root(), r.doc.arena())) return r;
    if (input[0] == '{' && detail::read_fixed_strings<true, false>(input, r.doc.root(), r.doc.arena())) return r;
  }
  r.doc.arena().reserve_bytes(estimate_arena_reserve(json.size(), /*no_strings=*/false));
  r.err = parser.run_inplace(r.doc);
  return r;
} catch (const std::bad_alloc&) {
  document_parse_result result;
  result.err.code = error_code::out_of_memory;
  return result;
}

namespace detail {
// Tiny inputs fit in two bounded, possibly overlapping word loads.
inline bool contains_quote(std::string_view text) noexcept {
  if (text.size() > 16) return std::memchr(text.data(), '"', text.size()) != nullptr;
  if (text.size() >= 8) {
    const auto first = swar_load(text.data());
    const auto last = swar_load(text.data() + text.size() - 8);
    return (swar_eq_fast(first, '"') | swar_eq_fast(last, '"')) != 0;
  }
  for (char byte : text) if (byte == '"') return true;
  return false;
}
} // namespace detail

// Keep common tiny-document parsing outside the large MT dispatch function.
inline document_parse_result parse(std::string_view json, parse_options opt) try {
  if (json.size() >= 1024u) return parse_large(json, opt);
  document_parse_result result;
  if (CHJSON_PARSE_DOM_NO_STRING_FASTPATH && !json.empty() &&
      !detail::contains_quote(json)) {
    no_string_parser parser;
    parser.opt = opt;
    result.err = parser.run_inplace(result.doc, json);
  } else {
    result.err = parse_in_situ_into(result.doc, json, opt);
  }
  return result;
} catch (const std::bad_alloc&) {
  document_parse_result result;
  result.err.code = error_code::out_of_memory;
  return result;
}

inline document parse_or_throw(std::string_view json, parse_options opt = {}) {
  auto r = parse(json, opt);
  if (r.err) throw std::runtime_error("chjson: parse failed");
  return std::move(r.doc);
}

inline document parse_in_situ_or_throw(std::string json, parse_options opt = {}) {
  auto r = parse_in_situ(std::move(json), opt);
  if (r.err) throw std::runtime_error("chjson: parse_in_situ failed");
  return std::move(r.doc);
}

inline void dump_to(std::string& out, const sv_value& v, bool pretty = false, int indent = 0);

namespace detail {
inline void dump_number(std::string& out, const sv_number_value& n) {
  if (n.is_int()) {
    detail::dump_int64(out, n.int_value());
    return;
  }
  if (n.has_raw()) {
    out.append(n.raw_data, static_cast<std::size_t>(n.raw_size()));
    return;
  }
  detail::dump_double(out, n.double_value());
}

template<bool IncludeEmpty = false>
inline bool dump_scalar(std::string& out, const sv_value& x) {
  switch (x.type()) {
    case sv_value::kind::null:
      out.append("null", 4);
      return true;
    case sv_value::kind::boolean:
      if (x.as_bool()) out.append("true", 4);
      else out.append("false", 5);
      return true;
    case sv_value::kind::number:
      dump_number(out, x.u.num);
      return true;
    case sv_value::kind::string:
      detail::dump_escaped(out, x.as_string_view());
      return true;
    default:
      if constexpr (IncludeEmpty) {
        if (x.is_array() && x.u.a.size == 0) { out.append("[]", 2); return true; }
        if (x.is_object() && x.u.o.size == 0) { out.append("{}", 2); return true; }
      }
      return false;
  }
}

// Keep the closing quote pending between adjacent strings, so the
// quote, comma and next opening quote can be appended together.
inline std::uint32_t dump_string_prefix(std::string& out, const sv_value* data, std::uint32_t n) {
  std::uint32_t i = 0;
  for (; i < n && data[i].is_string(); ++i) {
    const auto text = data[i].as_string_view();
    if (text.size() <= 16) break;
    if (i) out.append("\",\"", 3);
    else out.push_back('"');
    const auto first = find_first_escape(text);
    out.append(text.data(), first);
    if (first != text.size()) dump_escape_content(out, text.substr(first));
  }
  if (i) out.push_back('"');
  return i;
}

inline constexpr std::size_t k_max_batched_string_value = 128;
inline std::uint32_t dump_wide_string_object(std::string& out, const sv_member* data, std::uint32_t size);

inline void dump_container_to(std::string& out, const sv_value& v, bool pretty, int indent) {
  if (!pretty) {
    // Write flat arrays and objects directly before setting up the traversal stack.
    // If a nested value ends the shallow path, keep the completed root prefix
    // and resume the iterative writer at that member/element. A late nested
    // value must not make us serialize a large prefix twice.
    const std::size_t shallow_mark = out.size();
    std::size_t resume_mark = shallow_mark;
    std::uint32_t resume_index = 0;
    auto dump_shallow_object_of_scalars = [&](const sv_value& obj, bool root_object = false) -> bool {
      if (obj.type() != sv_value::kind::object) return false;
      const sv_member* data = obj.u.o.data;
      const std::uint32_t n = obj.u.o.size;
      out.push_back('{');
      if (n == 0) {
        out.push_back('}');
        return true;
      }
      for (std::uint32_t i = 0; i < n; ++i) {
        if (root_object) {
          resume_index = i;
          resume_mark = i ? out.size() : shallow_mark;
        }
        if (i) out.push_back(',');
        detail::dump_quoted<true>(out, data[i].first);
        if (!dump_scalar<true>(out, data[i].second)) return false;
      }
      out.push_back('}');
      return true;
    };

    auto try_dump_shallow = [&]() -> bool {
      const auto tk = v.type();
      if (tk == sv_value::kind::object) {
        const auto n = v.u.o.size;
        const auto* data = v.u.o.data;
        if (n >= 32 && data[0].second.is_string() && data[0].second.u.s.size <= k_max_batched_string_value) {
          const auto first = dump_wide_string_object(out, data, n);
          if (first) {
            if (first == n) return true;
            resume_index = first;
            resume_mark = out.size();
            return false;
          }
        }
        return dump_shallow_object_of_scalars(v, true);
      }
      if (tk != sv_value::kind::array) return false;

      const sv_value* data = v.u.a.data;
      const std::uint32_t n = v.u.a.size;
      out.push_back('[');
      if (n == 0) {
        out.push_back(']');
        return true;
      }
      auto first = static_cast<std::uint32_t>(dump_compact_array_prefix(out, data, n));
      if (first == 0 && n >= 32 && data[0].is_string() && data[0].u.s.size > 16) {
        first = dump_string_prefix(out, data, n);
      }
      for (std::uint32_t i = first; i < n; ++i) {
        resume_index = i;
        resume_mark = i ? out.size() : shallow_mark;
        if (i) out.push_back(',');
        const sv_value& e = data[i];
        if (dump_scalar<true>(out, e)) continue;
        if (!dump_shallow_object_of_scalars(e)) return false;
      }
      out.push_back(']');
      return true;
    };

    if (try_dump_shallow()) return;
    out.resize(resume_mark);

    struct frame {
      const sv_value* v;
      std::uint32_t idx;
      sv_value::kind k;
    };
    // Keep the on-stack buffer <4KB to avoid __chkstk probing overhead on Windows.
    // Grow to heap only for very deep nesting.
    constexpr std::size_t k_small_cap = 240;
    frame small[k_small_cap];
    detail::internal_array<frame> heap;
    frame* stack = small;
    std::size_t cap = k_small_cap;
    std::size_t sp = 0;
    stack[sp++] = frame{&v, resume_index, v.type()};

    while (sp != 0) {
      frame& f = stack[sp - 1];
      const sv_value& cur = *f.v;

      switch (f.k) {
        case sv_value::kind::null:
          out.append("null", 4);
          --sp;
          break;
        case sv_value::kind::boolean:
          if (cur.as_bool()) out.append("true", 4);
          else out.append("false", 5);
          --sp;
          break;
        case sv_value::kind::number:
          dump_number(out, cur.u.num);
          --sp;
          break;
        case sv_value::kind::string:
          detail::dump_escaped(out, cur.as_string_view());
          --sp;
          break;
        case sv_value::kind::array: {
          const sv_value* data = cur.u.a.data;
          const std::uint32_t n = cur.u.a.size;
          if (f.idx == 0) {
            out.push_back('[');
            if (n == 0) {
              out.push_back(']');
              --sp;
              break;
            }
          }
          if (f.idx == n) {
            out.push_back(']');
            --sp;
            break;
          }
          if (f.idx > 0) out.push_back(',');
          // Inline scalars to avoid extra stack frames.
          const sv_value& elem = data[f.idx++];
          switch (elem.type()) {
            case sv_value::kind::null:
              out.append("null", 4);
              break;
            case sv_value::kind::boolean:
              if (elem.as_bool()) out.append("true", 4);
              else out.append("false", 5);
              break;
            case sv_value::kind::number:
              dump_number(out, elem.u.num);
              break;
            case sv_value::kind::string:
              detail::dump_escaped(out, elem.as_string_view());
              break;
            default:
              if (sp == cap) {
                const std::size_t new_cap = cap * 2;
                auto grown = detail::internal_array<frame>(new_cap);
                for (std::size_t j = 0; j < cap; ++j) grown[j] = stack[j];
                heap = std::move(grown);
                stack = heap.get();
                cap = new_cap;
              }
              stack[sp++] = frame{&elem, 0u, elem.type()};
              break;
          }
          break;
        }
        case sv_value::kind::object: {
          const sv_member* data = cur.u.o.data;
          const std::uint32_t n = cur.u.o.size;
          if (f.idx == 0) {
            out.push_back('{');
            if (n == 0) {
              out.push_back('}');
              --sp;
              break;
            }
          }
          if (f.idx == n) {
            out.push_back('}');
            --sp;
            break;
          }
          if (f.idx > 0) out.push_back(',');
          const sv_member& kv = data[f.idx++];
          detail::dump_quoted<true>(out, kv.first);
          // Inline scalars to avoid extra stack frames.
          switch (kv.second.type()) {
            case sv_value::kind::null:
              out.append("null", 4);
              break;
            case sv_value::kind::boolean:
              if (kv.second.as_bool()) out.append("true", 4);
              else out.append("false", 5);
              break;
            case sv_value::kind::number:
              dump_number(out, kv.second.u.num);
              break;
            case sv_value::kind::string:
              detail::dump_escaped(out, kv.second.as_string_view());
              break;
            default:
              if (sp == cap) {
                const std::size_t new_cap = cap * 2;
                auto grown = detail::internal_array<frame>(new_cap);
                for (std::size_t j = 0; j < cap; ++j) grown[j] = stack[j];
                heap = std::move(grown);
                stack = heap.get();
                cap = new_cap;
              }
              stack[sp++] = frame{&kv.second, 0u, kv.second.type()};
              break;
          }
          break;
        }
      }
    }
    return;
  }

  switch (v.type()) {
    default: return; // Scalar values are handled by dump_to().
    case sv_value::kind::array: {
      const auto& a = v.as_array();
      out.push_back('[');
      const auto first = detail::dump_pretty_array_prefix(out, a.data, a.size(), indent);
      for (std::size_t idx = first; idx < a.size(); ++idx) {
        detail::dump_line(out, idx != 0, indent + 2);
        dump_to(out, a[idx], /*pretty=*/true, indent + 2);
      }
      if (!a.empty()) detail::dump_line(out, false, indent);
      out.push_back(']');
      return;
    }
    case sv_value::kind::object: {
      const auto& o = v.as_object();
      out.push_back('{');
      for (std::size_t idx = 0; idx < o.size(); ++idx) {
        detail::dump_line(out, idx != 0, indent + 2);
        detail::dump_escaped(out, o[idx].first);
        out.append(": ", 2);
        dump_to(out, o[idx].second, /*pretty=*/true, indent + 2);
      }
      if (!o.empty()) detail::dump_line(out, false, indent);
      out.push_back('}');
      return;
    }
  }
}

// Start a wide root object with a buffered run of plain string members.
// Finish its scalar members here and return the first nested member.
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__clang__) || defined(__GNUC__)
__attribute__((noinline))
#endif
inline std::uint32_t dump_wide_string_object(std::string& out, const sv_member* data, std::uint32_t size) {
  char buffer[1024];
  buffer[0] = '{';
  char* cursor = buffer + 1;
  std::uint32_t i = 0;
  for (; i < size && data[i].second.is_string(); ++i) {
    const auto key = data[i].first;
    const auto text = data[i].second.as_string_view();
    if (key.size() > 32 || text.size() > k_max_batched_string_value ||
        needs_escaping(key) || needs_escaping(text)) break;
    const auto needed = key.size() + text.size() + 6;
    if (static_cast<std::size_t>(buffer + sizeof(buffer) - cursor) < needed) {
      out.append(buffer, static_cast<std::size_t>(cursor - buffer));
      cursor = buffer;
    }
    if (i) *cursor++ = ',';
    *cursor++ = '"';
    copy_token_bytes(cursor, key.data(), key.size());
    cursor += key.size();
    std::memcpy(cursor, "\":\"", 3);
    cursor += 3;
    copy_token_bytes(cursor, text.data(), text.size());
    cursor += text.size();
    *cursor++ = '"';
  }
  if (!i) return 0;
  out.append(buffer, static_cast<std::size_t>(cursor - buffer));

  for (; i < size; ++i) {
    const auto mark = out.size();
    out.push_back(',');
    dump_quoted<true>(out, data[i].first);
    if (!dump_scalar<true>(out, data[i].second)) {
      out.resize(mark);
      return i;
    }
  }
  out.push_back('}');
  return i;
}

} // namespace detail

inline void dump_to(std::string& out, const sv_value& v, bool pretty, int indent) {
  if (!detail::dump_scalar(out, v)) detail::dump_container_to(out, v, pretty, indent);
}

// Forward declaration: forced-mt dump() wrapper calls this.
inline void dump_to_mt(std::string& out, const sv_value& v, dump_mt_options opt);

namespace detail {

inline std::size_t estimate_dump_reserve(const sv_value& v, bool pretty) {
  (void)pretty;
  switch (v.type()) {
    case sv_value::kind::null: return 4;
    case sv_value::kind::boolean: return 5;
    case sv_value::kind::number: {
      // int64 or token/double
      return v.is_int() ? 24u : 32u;
    }
    case sv_value::kind::string:
      return 2 + v.as_string_view().size();
    case sv_value::kind::array: {
      const auto& a = v.as_array();
      std::size_t sum = 2; // [ ]
      if (!a.empty()) sum += (a.size() - 1);
      for (const auto& e : a) sum += estimate_dump_reserve(e, pretty);
      return sum;
    }
    case sv_value::kind::object: {
      const auto& o = v.as_object();
      std::size_t sum = 2; // { }
      if (!o.empty()) sum += (o.size() - 1);
      for (auto kv : o) {
        sum += 2 + kv.first.size();
        sum += 1; // ':'
        sum += estimate_dump_reserve(kv.second, pretty);
      }
      return sum;
    }
  }
  return 256;
}

inline std::string dump_with_reserve(const sv_value& v, bool pretty) {
  struct dump_reserve_hints {
    std::size_t compact{0};
    std::size_t pretty{0};
    std::size_t compact_shape{0};
    std::size_t pretty_shape{0};
  };
  thread_local dump_reserve_hints hints;

  std::string out;
  std::size_t& hint = pretty ? hints.pretty : hints.compact;
  const std::size_t items = v.is_array() ? v.as_array().size() :
                            v.is_object() ? v.as_object().size() :
                            v.is_string() ? v.as_string_view().size() : 0;
  const std::size_t shape = items * 8u + static_cast<std::size_t>(v.type());
  auto& cached_shape = pretty ? hints.pretty_shape : hints.compact_shape;
  if (shape != cached_shape) { hint = 0; cached_shape = shape; }

  std::size_t measured = hint;
  if (hint != 0) {
    detail::maybe_reserve_small_aware(out, hint);
  } else {
    // As with value, avoid a new sizing pass for small numeric arrays.
    constexpr std::size_t max_hint = 16u * 1024u * 1024u;
    if (v.type() == sv_value::kind::array) {
      if (v.u.a.size >= 16) {
        if (!v.u.a.data[0].is_number() ||
            (items >= CHJSON_DUMP_MT_MIN_ITEMS && detail::effective_threads(0) > 1)) {
          measured = detail::primitive_array_size(v.u.a.data, items, pretty);
        }
        const std::size_t guess = measured ? measured : std::min<std::size_t>(max_hint, items * 64u + 2u);
        detail::maybe_reserve_small_aware(out, guess);
      }
    } else if (v.type() == sv_value::kind::object) {
      if (v.u.o.size >= 16) {
        const std::size_t guess = std::min<std::size_t>(max_hint, static_cast<std::size_t>(v.u.o.size) * 64u + 2u);
        detail::maybe_reserve_small_aware(out, guess);
      }
    }
  }

  // Heuristic default dump():
  // - Keep small/medium dumps single-threaded.
  // - Enable pooled MT dump only when it is likely to pay off.
  bool use_mt = false;
  constexpr std::size_t k_mt_min_items = CHJSON_DUMP_MT_MIN_ITEMS;
  constexpr std::size_t k_mt_min_bytes = CHJSON_DUMP_MT_MIN_BYTES;
  if (detail::effective_threads(0) > 1) {
    if (v.type() == sv_value::kind::array) {
      if (v.u.a.size >= k_mt_min_items) {
        const std::size_t est = measured ? measured : detail::estimate_dump_reserve(v, pretty);
        use_mt = (est >= k_mt_min_bytes);
      }
    } else if (v.type() == sv_value::kind::object) {
      if (v.u.o.size >= k_mt_min_items) {
        const std::size_t est = (hint != 0) ? hint : detail::estimate_dump_reserve(v, pretty);
        use_mt = (est >= k_mt_min_bytes);
      }
    }
  }

  if (!use_mt) {
    dump_to(out, v, pretty, 0);
  } else {
    dump_mt_options opt;
    opt.pretty = pretty;
    opt.max_threads = 0;
    opt.min_parallel_items = k_mt_min_items;
    opt.max_parallel_depth = 1;
    dump_to_mt(out, v, opt);
  }

  constexpr std::size_t max_hint = 16u * 1024u * 1024u;
  const std::size_t sz = out.size();
  hint = (sz > max_hint) ? max_hint : sz;
  return out;
}

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline std::string integer_string(std::int64_t value) {
  char digits[20]; // Includes the sign of INT64_MIN.
  const auto end = std::to_chars(digits, digits + sizeof(digits), value).ptr;
  return std::string(digits, static_cast<std::size_t>(end - digits));
}

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline std::string dump_string_or_container(const sv_value& v, bool pretty) {
  if (v.is_string() && v.as_string_view().size() <= 16) {
    if (v.as_string_view().empty()) return "\"\"";
    char quoted[2 + 16 * 6];
    const auto size = write_short_quoted<false>(quoted, v.as_string_view());
    return std::string(quoted, size);
  }
  return dump_with_reserve(v, pretty);
}

} // namespace detail

inline std::string dump(const sv_value& v, bool pretty = false) {
  if (v.is_null()) return "null";
  if (v.is_bool()) {
    // Keep the literal lengths constant for the short-string constructors.
    if (v.as_bool()) return std::string("true", 4);
    return std::string("false", 5);
  }
  if (v.is_number()) {
    const auto& n = v.u.num;
    if (n.has_raw() && !n.is_int()) {
      const auto length = n.raw_size();
      if (length >= 4 && length <= 8) {
        // Two bounded, possibly overlapping words cover the entire short token.
        std::string out(8, '\0');
        detail::copy_token_bytes(out.data(), n.raw_data, length);
        out.resize(length);
        return out;
      }
      return std::string(n.raw_data, length);
    }
    if (n.is_int()) {
      const auto value = n.int_value();
      if (static_cast<std::uint64_t>(value) < 10)
        return std::string(1, static_cast<char>('0' + value));
      return detail::integer_string(value);
    }
    std::string out;
    detail::dump_double(out, n.double_value());
    return out;
  }
  return detail::dump_string_or_container(v, pretty);
}

// Multithreaded dump for arena-backed DOM values (sv_value).
namespace detail {

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__clang__) || defined(__GNUC__)
__attribute__((noinline))
#endif
// Each worker keeps its string for the next call on this thread. Size
// new chunks once, then let repeated calls reuse the existing allocation.
inline void prepare_array_chunk(std::string& buf, const sv_value* data, std::size_t count, bool pretty) {
  if (buf.empty() || buf.capacity() < count) {
    const auto size = primitive_array_size(data, count, pretty);
    buf.reserve(size ? size : count * (pretty ? 96u : 80u));
  }
  buf.clear();
}

} // namespace detail

inline void dump_to_mt(std::string& out, const sv_value& v, dump_mt_options opt = {}) {
  // Fast reject: only parallelize top-level arrays/objects that are large enough.
  // Avoids per-call async/scheduler overhead for tiny payloads in hot loops.
  if (opt.max_parallel_depth == 0) {
    dump_to(out, v, opt.pretty, 0);
    return;
  }

  if (v.type() == sv_value::kind::array) {
    if (v.u.a.size < opt.min_parallel_items) {
      dump_to(out, v, opt.pretty, 0);
      return;
    }
  } else if (v.type() == sv_value::kind::object) {
    if (v.u.o.size < opt.min_parallel_items) {
      dump_to(out, v, opt.pretty, 0);
      return;
    }
  } else {
    dump_to(out, v, opt.pretty, 0);
    return;
  }

  const unsigned threads = detail::effective_threads(opt.max_threads);
  if (threads <= 1) {
    dump_to(out, v, opt.pretty, 0);
    return;
  }

  using mt_ctx = detail::dump_mt_context;
  auto& ctx = detail::dump_context_stash();

  // Only parallelize top-level array/object; nested parallelism is limited by opt.max_parallel_depth.
  // Primitive values fall back to the existing single-thread code.
  struct mt {
    static void dump_value(std::string& out, const sv_value& v, int indent, unsigned depth, const dump_mt_options& opt, unsigned threads, mt_ctx& ctx) {
      if (!opt.pretty) {
        if (v.type() == sv_value::kind::array) {
          const auto& a = v.as_array();
          if (detail::should_parallelize_container(a.size(), depth, opt, threads)) {
            const unsigned used = threads > static_cast<unsigned>(a.size()) ? static_cast<unsigned>(a.size()) : threads;
            if (ctx.chunks.size() < used) ctx.chunks.resize(used);
            const std::size_t n = a.size();
            const std::size_t base = n / used;
            const std::size_t rem = n % used;
            if (ctx.futures.size() < used) ctx.futures.resize(used);
            detail::future_join_guard<decltype(ctx.futures)> join{ctx.futures, used};
            std::size_t begin = 0;
            for (unsigned t = 0; t < used; ++t) {
              const std::size_t len = base + (t < rem ? 1u : 0u);
              const std::size_t end = begin + len;
              ctx.futures[t] = detail::mt_pool().submit([&, t, begin, end]() {
                std::string& buf = ctx.chunks[t];
                const auto count = end - begin;
                const auto* data = a.data + begin;
                detail::prepare_array_chunk(buf, data, count, false);
                const auto first = begin + detail::dump_compact_array_prefix(buf, data, count);
                for (std::size_t i = first; i < end; ++i) {
                  if (i != begin) buf.push_back(',');
                  dump_to(buf, a[i], /*pretty=*/false, 0);
                }
              });
              begin = end;
            }
            for (unsigned t = 0; t < used; ++t) ctx.futures[t].get();
            out.push_back('[');
            detail::append_dump_chunks(out, ctx.chunks.data(), used, true, ']');
            return;
          }
        } else if (v.type() == sv_value::kind::object) {
          const auto& o = v.as_object();
          if (detail::should_parallelize_container(o.size(), depth, opt, threads)) {
            const unsigned used = threads > static_cast<unsigned>(o.size()) ? static_cast<unsigned>(o.size()) : threads;
            if (ctx.chunks.size() < used) ctx.chunks.resize(used);
            const std::size_t n = o.size();
            const std::size_t base = n / used;
            const std::size_t rem = n % used;
            if (ctx.futures.size() < used) ctx.futures.resize(used);
            detail::future_join_guard<decltype(ctx.futures)> join{ctx.futures, used};
            std::size_t begin = 0;
            for (unsigned t = 0; t < used; ++t) {
              const std::size_t len = base + (t < rem ? 1u : 0u);
              const std::size_t end = begin + len;
              ctx.futures[t] = detail::mt_pool().submit([&, t, begin, end]() {
                std::string& buf = ctx.chunks[t];
                buf.clear();
                buf.reserve((end - begin) * 96u);
                for (std::size_t i = begin; i < end; ++i) {
                  if (i != begin) buf.push_back(',');
                  detail::dump_quoted<true>(buf, o[i].first);
                  dump_to(buf, o[i].second, /*pretty=*/false, 0);
                }
              });
              begin = end;
            }
            for (unsigned t = 0; t < used; ++t) ctx.futures[t].get();
            out.push_back('{');
            detail::append_dump_chunks(out, ctx.chunks.data(), used, true, '}');
            return;
          }
        }

        dump_to(out, v, /*pretty=*/false, 0);
        return;
      }

      // pretty
      if (v.type() == sv_value::kind::array) {
        const auto& a = v.as_array();
        out.push_back('[');
        if (a.empty()) {
          out.push_back(']');
          return;
        }
        out.push_back('\n');
        const bool par = detail::should_parallelize_container(a.size(), depth, opt, threads);
        if (!par) {
          for (std::size_t i = 0; i < a.size(); ++i) {
            detail::dump_indent(out, indent + 2);
            dump_to(out, a[i], /*pretty=*/true, indent + 2);
            if (i + 1 != a.size()) out.push_back(',');
            out.push_back('\n');
          }
          detail::dump_indent(out, indent);
          out.push_back(']');
          return;
        }

        const unsigned used = threads > static_cast<unsigned>(a.size()) ? static_cast<unsigned>(a.size()) : threads;
        if (ctx.chunks.size() < used) ctx.chunks.resize(used);
        const std::size_t n = a.size();
        const std::size_t base = n / used;
        const std::size_t rem = n % used;
        if (ctx.futures.size() < used) ctx.futures.resize(used);
        detail::future_join_guard<decltype(ctx.futures)> join{ctx.futures, used};
        std::size_t begin = 0;
        for (unsigned t = 0; t < used; ++t) {
          const std::size_t len = base + (t < rem ? 1u : 0u);
          const std::size_t end = begin + len;
          ctx.futures[t] = detail::mt_pool().submit([&, t, begin, end]() {
            std::string& buf = ctx.chunks[t];
            detail::prepare_array_chunk(buf, a.data + begin, end - begin, true);
            const auto first = detail::dump_pretty_array_prefix(buf, a.data + begin, end - begin, indent, true, end == a.size());
            for (std::size_t i = begin + first; i < end; ++i) {
              detail::dump_indent(buf, indent + 2);
              dump_to(buf, a[i], /*pretty=*/true, indent + 2);
              if (i + 1 != a.size()) buf.push_back(',');
              buf.push_back('\n');
            }
          });
          begin = end;
        }
        for (unsigned t = 0; t < used; ++t) ctx.futures[t].get();
        detail::append_dump_chunks(out, ctx.chunks.data(), used, false, ']', indent);
        return;
      }
      if (v.type() == sv_value::kind::object) {
        const auto& o = v.as_object();
        out.push_back('{');
        if (o.empty()) {
          out.push_back('}');
          return;
        }
        out.push_back('\n');
        const bool par = detail::should_parallelize_container(o.size(), depth, opt, threads);
        if (!par) {
          for (std::size_t i = 0; i < o.size(); ++i) {
            detail::dump_indent(out, indent + 2);
            detail::dump_escaped(out, o[i].first);
            out.append(": ", 2);
            dump_to(out, o[i].second, /*pretty=*/true, indent + 2);
            if (i + 1 != o.size()) out.push_back(',');
            out.push_back('\n');
          }
          detail::dump_indent(out, indent);
          out.push_back('}');
          return;
        }

        const unsigned used = threads > static_cast<unsigned>(o.size()) ? static_cast<unsigned>(o.size()) : threads;
        if (ctx.chunks.size() < used) ctx.chunks.resize(used);
        const std::size_t n = o.size();
        const std::size_t base = n / used;
        const std::size_t rem = n % used;
        if (ctx.futures.size() < used) ctx.futures.resize(used);
        detail::future_join_guard<decltype(ctx.futures)> join{ctx.futures, used};
        std::size_t begin = 0;
        for (unsigned t = 0; t < used; ++t) {
          const std::size_t len = base + (t < rem ? 1u : 0u);
          const std::size_t end = begin + len;
          ctx.futures[t] = detail::mt_pool().submit([&, t, begin, end]() {
            std::string& buf = ctx.chunks[t];
            buf.clear();
            buf.reserve((end - begin) * 128u);
            for (std::size_t i = begin; i < end; ++i) {
              detail::dump_indent(buf, indent + 2);
              detail::dump_escaped(buf, o[i].first);
              buf.append(": ", 2);
              dump_to(buf, o[i].second, /*pretty=*/true, indent + 2);
              if (i + 1 != o.size()) buf.push_back(',');
              buf.push_back('\n');
            }
          });
          begin = end;
        }
        for (unsigned t = 0; t < used; ++t) ctx.futures[t].get();
        detail::append_dump_chunks(out, ctx.chunks.data(), used, false, '}', indent);
        return;
      }

      dump_to(out, v, /*pretty=*/true, indent);
    }
  };

  mt::dump_value(out, v, /*indent=*/0, /*depth=*/0, opt, threads, ctx);
}

inline std::string dump_mt(const sv_value& v, dump_mt_options opt = {}) {
  std::string out;
  // Same rationale as value-version: avoid the estimator cost on tiny inputs.
  if (v.type() == sv_value::kind::array) {
    if (v.u.a.size >= 32) detail::maybe_reserve_small_aware(out, detail::estimate_dump_reserve(v, opt.pretty));
  } else if (v.type() == sv_value::kind::object) {
    if (v.u.o.size >= 32) detail::maybe_reserve_small_aware(out, detail::estimate_dump_reserve(v, opt.pretty));
  }
  dump_to_mt(out, v, opt);
  return out;
}

} // namespace chjson
