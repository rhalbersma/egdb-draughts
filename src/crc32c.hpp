//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// CRC32C (Castagnoli, as in iSCSI and ext4): with the SSE4.2 instruction on x86, the CRC32 instructions on ARMv8, and
// a table elsewhere. All three give the same value.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if (defined(__SSE4_2__) || defined(__AVX__)) && (defined(__x86_64__) || defined(_M_X64))
#define CRC32C_X86 1
#include <nmmintrin.h>
#elif defined(__ARM_FEATURE_CRC32) && (defined(__aarch64__) || defined(_M_ARM64))
#define CRC32C_ARM 1
#include <arm_acle.h>
#endif

namespace crc32c_detail {

// the byte table of the reflected polynomial 0x82f63b78
inline constexpr std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
                std::uint32_t r = i;
                for (int k = 0; k < 8; ++k) r = (r & 1) ? (r >> 1) ^ 0x82f63b78u : r >> 1;
                t[i] = r;
        }
        return t;
}();

inline std::uint32_t by_table(std::uint32_t c, std::uint8_t const* p, std::size_t n) noexcept
{
        for (std::size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
        return c;
}

}       // namespace crc32c_detail

// the CRC of p[0, n), continued from crc (0 to start)
inline std::uint32_t crc32c(std::uint32_t crc, std::uint8_t const* p, std::size_t n) noexcept
{
        std::uint32_t c = ~crc;
        std::size_t i = 0;
#if defined(CRC32C_X86)
        std::uint64_t c64 = c;
        for (; i + 8 <= n; i += 8) { std::uint64_t x; std::memcpy(&x, p + i, 8); c64 = _mm_crc32_u64(c64, x); }
        c = std::uint32_t(c64);
        for (; i < n; ++i) c = _mm_crc32_u8(c, p[i]);
#elif defined(CRC32C_ARM)
        for (; i + 8 <= n; i += 8) { std::uint64_t x; std::memcpy(&x, p + i, 8); c = __crc32cd(c, x); }
        for (; i < n; ++i) c = __crc32cb(c, p[i]);
#endif
        c = crc32c_detail::by_table(c, p + i, n - i);   // the rest (all of it without the instructions)
        return ~c;
}

// the same without the instructions, to test them against
inline std::uint32_t crc32c_by_table(std::uint32_t crc, std::uint8_t const* p, std::size_t n) noexcept
{
        return ~crc32c_detail::by_table(~crc, p, n);
}
