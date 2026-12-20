//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Test of the lookup's line functions of tables.hpp against plain references, in whichever form the build compiles:
// AVX2 and BMI2 (-march=native on x86), or the portable code (-march=x86-64, or ARM). Random pages: the line of a
// position from the page header (counts16, totals32, Elias-Fano), the symbol of a position in a line of 12- or 10-bit
// codes (plain and tagged lengths), and CRC32C (the instruction where there is one, against the table and a known
// value).
//
// build: g++-14 -std=c++23 -O2 -march=native  -I<xstd-ints>/include syzygy_layouts/simd_test.cpp -o simd_test
//        g++-14 -std=c++23 -O2 -march=x86-64  -I<xstd-ints>/include syzygy_layouts/simd_test.cpp -o simd_test_portable
// usage: simd_test [pages = 20000]

#include "tables.hpp"
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, std::string const& what)
{
        if (!ok && ++failures <= 10) std::cerr << "FAIL: " << what << '\n';
}

std::mt19937_64 rng(2026);
std::uint32_t below(std::uint32_t n) { return std::uint32_t(rng() % n); }

// the line of position t given the first position of each line, and t within it
std::pair<std::size_t, std::uint32_t> reference_line(std::vector<std::uint32_t> const& starts, std::uint32_t t)
{
        std::size_t j = 0;
        while (j + 1 < starts.size() && starts[j + 1] <= t) ++j;
        return { j, t - starts[j] };
}

// line sizes for one page: n lines of 1 to max positions (some long, most short, as in a table)
std::vector<std::uint32_t> line_sizes(std::size_t n, std::uint32_t max)
{
        std::vector<std::uint32_t> s(n);
        for (auto& x : s) x = 1 + (below(4) == 0 ? below(max) : below(std::min<std::uint32_t>(max, 64)));
        return s;
}

std::vector<std::uint32_t> starts_of(std::vector<std::uint32_t> const& sizes)
{
        std::vector<std::uint32_t> st(sizes.size());
        for (std::size_t j = 1; j < sizes.size(); ++j) st[j] = st[j - 1] + sizes[j - 1];
        return st;
}

void test_counts16()
{
        alignas(64) std::uint8_t page[4096] = {};
        auto const sizes = line_sizes(62, 65536);
        for (std::size_t j = 0; j < 62; ++j) { std::uint16_t const c = std::uint16_t(sizes[j] - 1); std::memcpy(page + 2 * j, &c, 2); }
        auto const st = starts_of(sizes);
        std::uint32_t const total = st.back() + sizes.back();
        for (int q = 0; q < 50; ++q) {
                std::uint32_t const t0 = q == 0 ? 0 : q == 1 ? total - 1 : below(total);
                std::uint32_t t = t0;
                std::size_t const j = sl::line_counts16(page, t);
                auto const [rj, rt] = reference_line(st, t0);
                check(j == rj && t == rt, "counts16 at " + std::to_string(t0));
        }
}

void test_totals32()
{
        alignas(64) std::uint8_t page[4096] = {};
        auto const sizes = line_sizes(60, 1u << 20);
        auto const st = starts_of(sizes);
        for (std::size_t j = 0; j < 60; ++j) std::memcpy(page + 4 * j, &st[j], 4);
        for (std::size_t j = 60; j < 64; ++j) { std::uint32_t const meta = std::uint32_t(rng()); std::memcpy(page + 4 * j, &meta, 4); }
        std::uint32_t const total = st.back() + sizes.back();
        for (int q = 0; q < 50; ++q) {
                std::uint32_t const t0 = q == 0 ? 0 : q == 1 ? total - 1 : below(total);
                std::uint32_t t = t0;
                std::size_t const j = sl::line_totals32(page, t);
                auto const [rj, rt] = reference_line(st, t0);
                check(j == rj && t == rt, "totals32 at " + std::to_string(t0));
        }
}

void test_eliasfano()
{
        alignas(64) std::uint8_t page[4096 + 64] = {};
        std::size_t const n = 2 + below(61);
        auto const sizes = line_sizes(n, 1u << 16);
        auto const st = starts_of(sizes);
        std::uint32_t const total = st.back() + sizes.back();
        std::size_t hdr = 2;
        while (!sl::ef_header(st, total, hdr, page)) { std::memset(page, 0, sizeof page); if (++hdr > 4) return; }
        for (int q = 0; q < 50; ++q) {
                std::uint32_t const t0 = q == 0 ? 0 : q == 1 ? total - 1 : below(total);
                std::uint32_t t = t0;
                std::size_t h = 0;
                std::size_t const j = sl::line_eliasfano(page, t, h);
                auto const [rj, rt] = reference_line(st, t0);
                check(j == rj && t == rt && h == hdr, "eliasfano at " + std::to_string(t0) + " of " + std::to_string(n) + " lines");
        }
}

template<int W, std::size_t CODES>
void test_line()
{
        constexpr std::uint32_t NSYM = 1u << W;
        std::vector<std::uint32_t> len(NSYM), lenf(NSYM);
        for (std::uint32_t s = 0; s < NSYM; ++s) {
                len[s] = 1 + (below(8) == 0 ? below(1u << 18) : below(40));
                lenf[s] = len[s] | (below(1u << 13) << 19);    // the positions in bits 0..18, tags above
        }
        alignas(64) std::uint8_t line[256] = {};               // a line, and room for the 16-byte loads past it
        std::vector<unsigned> codes(CODES);
        for (std::size_t k = 0; k < CODES; ++k) {
                codes[k] = below(NSYM);
                for (int b = 0; b < W; ++b) if (codes[k] >> b & 1) line[(W * k + std::size_t(b)) / 8] |= std::uint8_t(1u << ((W * k + std::size_t(b)) % 8));
        }
        std::uint64_t total = 0;
        for (unsigned c : codes) total += len[c];
        for (int q = 0; q < 50; ++q) {
                std::uint32_t const r0 = q == 0 ? 0 : q == 1 ? std::uint32_t(total - 1) : std::uint32_t(rng() % total);
                std::size_t k = 0;
                std::uint32_t rr = r0;
                while (rr >= len[codes[k]]) rr -= len[codes[k++]];
                std::uint32_t rel = r0;
                unsigned const s = sl::code_in_line<W, CODES>(len.data(), line, rel);
                check(s == codes[k] && rel == rr, "code_in_line W=" + std::to_string(W) + " at " + std::to_string(r0));
                std::uint32_t relf = r0, entry = 0;
                unsigned const sf = sl::code_in_line_tagged<W, CODES>(lenf.data(), line, relf, entry);
                check(sf == codes[k] && relf == rr && entry == lenf[codes[k]], "code_in_line_tagged W=" + std::to_string(W) + " at " + std::to_string(r0));
        }
}

void test_crc()
{
        std::uint8_t const nine[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
        check(crc32c(0, nine, 9) == 0xe3069283u, "crc32c of 123456789");
        check(crc32c_by_table(0, nine, 9) == 0xe3069283u, "crc32c (table) of 123456789");
        std::vector<std::uint8_t> b(5000);
        for (auto& x : b) x = std::uint8_t(rng());
        for (int q = 0; q < 200; ++q) {
                std::size_t const off = below(64), n = below(4000);
                std::uint32_t const seed = q % 2 ? std::uint32_t(rng()) : 0;
                check(crc32c(seed, b.data() + off, n) == crc32c_by_table(seed, b.data() + off, n), "crc32c against the table, " + std::to_string(n) + " bytes");
                std::size_t const cut = n ? below(std::uint32_t(n)) : 0;      // in two parts: the same value
                check(crc32c(crc32c(seed, b.data() + off, cut), b.data() + off + cut, n - cut) == crc32c(seed, b.data() + off, n), "crc32c in two parts");
        }
}

}       // namespace

int main(int argc, char* argv[])
{
        int const pages = argc > 1 ? std::stoi(argv[1]) : 20000;
#if defined(__AVX2__) && defined(__BMI2__)
        std::cout << "form: AVX2 and BMI2";
#else
        std::cout << "form: portable";
#endif
#if defined(CRC32C_X86)
        std::cout << ", CRC32C by SSE4.2\n";
#elif defined(CRC32C_ARM)
        std::cout << ", CRC32C by the ARMv8 instructions\n";
#else
        std::cout << ", CRC32C by table\n";
#endif
        for (int p = 0; p < pages; ++p) {
                test_counts16();
                test_totals32();
                test_eliasfano();
                test_line<12, 42>();
                test_line<10, 50>();
        }
        test_crc();
        std::cout << pages << " random pages of each kind: " << (failures ? "FAILED" : "passed") << " (" << failures << " failures)\n";
        return failures != 0;
}
