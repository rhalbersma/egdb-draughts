//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// The study's table files and their lookups. A sub-table of a Syzygy WDL table (one side to move of one pawn file)
// is stored as
//   <p>.dat   pages of 4,096 bytes (layout.hpp)
//   <p>.pri   u64 per page: its first position
//   <p>.top   u64 per 512 pages: top[k] = pri[512 k] (512 entries of pri are 4 KiB: the search in pri stays in one page)
//   <p>.gra   u32 symbols, then 3 bytes per symbol (two 12-bit children; a terminal: its value and 0xfff), as in the
//             Syzygy files
//   <p>.huf   Huffman codes only: shortest and longest code, then per length the first symbol and the first code
//   <p>.man   the manifest, "key value" lines
// A lookup of index x: the page by a binary search over top and then over the 512 entries of pri it points at; the
// line from the page header; the symbol by adding symbol lengths along the line; the
// value by walking down the symbol's rules.

#include "layout.hpp"
#include <xstd/ints/memory.hpp>      // align_up
#include "../src/crc32c.hpp"
#include "../src/mapped_file.hpp"
#if defined(__AVX2__) || defined(__BMI2__)
#include <immintrin.h>
#elif defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif
#include <algorithm>
#include <atomic>
#include <array>
#include <bit>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace sl {

// ---- grammar and codes

struct Grammar {
        unsigned nsym = 0;
        std::vector<std::uint16_t> left, right;
        std::vector<std::uint32_t> len;                         // positions
        std::vector<std::uint8_t> val;                          // a terminal's value, else 0xff
        std::vector<std::uint16_t> val12;                       // a terminal's value in full (12 bits), else 0xffff
        std::vector<std::uint8_t> sympat;                       // 3 bytes per symbol
};

inline Grammar grammar_from_sympat(std::uint8_t const* p, unsigned n)
{
        Grammar g;
        g.nsym = n;
        g.left.assign(n, 0); g.right.assign(n, 0); g.len.assign(n, 0); g.val.assign(n, 0xff); g.val12.assign(n, 0xffff);
        g.sympat.assign(p, p + 3 * std::size_t(n));
        std::vector<unsigned> stack;
        for (unsigned s0 = 0; s0 < n; ++s0) {
                stack.push_back(s0);
                while (!stack.empty()) {
                        unsigned const s = stack.back();
                        if (g.len[s]) { stack.pop_back(); continue; }
                        std::uint8_t const* w = p + 3 * std::size_t(s);
                        unsigned const s1 = unsigned((w[1] & 0xf) << 8 | w[0]), s2 = unsigned(w[2] << 4 | w[1] >> 4);
                        if (s2 == 0xfff) { g.len[s] = 1; g.val[s] = w[0]; g.val12[s] = std::uint16_t(s1); g.left[s] = g.right[s] = std::uint16_t(s); stack.pop_back(); continue; }
                        if (s1 >= n || s2 >= n) { std::fprintf(stderr, "grammar: bad symbol\n"); std::exit(1); }
                        if (!g.len[s1]) { stack.push_back(s1); continue; }
                        if (!g.len[s2]) { stack.push_back(s2); continue; }
                        g.left[s] = std::uint16_t(s1); g.right[s] = std::uint16_t(s2); g.len[s] = g.len[s1] + g.len[s2];
                        stack.pop_back();
                }
        }
        return g;
}

// the 3-byte form of a grammar given as rules (a terminal: left == right == itself, value in val)
inline std::vector<std::uint8_t> sympat_of(std::vector<std::uint16_t> const& left, std::vector<std::uint16_t> const& right, std::vector<std::uint8_t> const& val)
{
        std::vector<std::uint8_t> p(3 * left.size());
        for (std::size_t s = 0; s < left.size(); ++s) {
                unsigned const a = val[s] != 0xff ? val[s] : left[s], b = val[s] != 0xff ? 0xfffu : right[s];
                p[3 * s] = std::uint8_t(a); p[3 * s + 1] = std::uint8_t(a >> 8 | (b & 0xf) << 4); p[3 * s + 2] = std::uint8_t(b >> 4);
        }
        return p;
}

// the same with terminal values of up to 12 bits (value[s] for a terminal, 0xffff otherwise)
inline std::vector<std::uint8_t> sympat_of12(std::vector<std::uint16_t> const& left, std::vector<std::uint16_t> const& right, std::vector<std::uint16_t> const& value)
{
        std::vector<std::uint8_t> p(3 * left.size());
        for (std::size_t s = 0; s < left.size(); ++s) {
                unsigned const a = value[s] != 0xffff ? value[s] : left[s], b = value[s] != 0xffff ? 0xfffu : right[s];
                p[3 * s] = std::uint8_t(a); p[3 * s + 1] = std::uint8_t(a >> 8 | (b & 0xf) << 4); p[3 * s + 2] = std::uint8_t(b >> 4);
        }
        return p;
}

// canonical Huffman codes as the Syzygy files have them: the symbols are numbered by code length, the longest first
struct Huffman {
        int min_len = 0, max_len = 0;
        std::uint16_t offset[40] = {};                          // by length: the first symbol of that length
        std::uint64_t base[40] = {};                            // by length: the first code of that length, left-aligned
        int length(unsigned s) const { for (int l = min_len; l < max_len; ++l) if (s >= offset[l]) return l; return max_len; }
        // a symbol that occurs only inside other symbols has no code: its number does not come back from decoding
        bool has_code(unsigned s) const
        {
                int const n = length(s);
                std::uint64_t const left = code(s, n) << (64 - n);
                int l = min_len;
                while (l < max_len && left < base[l]) ++l;
                return l == n && left >= base[l] && unsigned(offset[l]) + unsigned((left - base[l]) >> (64 - l)) == s;
        }
        std::uint64_t code(unsigned s, int l) const { return (base[l] >> (64 - l)) + (s - offset[l]); }    // right-aligned
};

// ---- a sub-table as taken from the Syzygy file

struct Source {
        std::string name;                                       // the table
        int k = 0;                                              // the sub-table's number in its file
        std::uint64_t tb_size = 0;
        bool is_const = false;
        int const_value = 0;
        unsigned block_bytes = 64;                              // his block size
        Grammar g;
        Huffman h;
        std::vector<std::uint16_t> seq;                         // the symbols, covering at least tb_size positions
        std::string id() const { return name + "." + std::to_string(k); }
};

// ---- files

inline std::uint32_t crc32c(std::uint8_t const* p, std::size_t n, std::uint32_t crc = 0) { return ::crc32c(crc, p, n); }

// a hint to fetch the cache line of p
inline void prefetch_line(void const* p) noexcept
{
#if defined(__GNUC__) || defined(__clang__)
        __builtin_prefetch(p, 0, 3);
#elif defined(_M_X64) || defined(_M_IX86)
        _mm_prefetch(static_cast<char const*>(p), _MM_HINT_T0);
#endif
}

// the bit of the r-th one (from 1) of z, which has at least r ones
inline unsigned select_one(std::uint64_t z, std::uint32_t r) noexcept
{
#if defined(__BMI2__)
        return unsigned(_tzcnt_u64(_pdep_u64(std::uint64_t(1) << (r - 1), z)));
#else
        for (; r > 1; --r) z &= z - 1;
        return unsigned(std::countr_zero(z));
#endif
}

inline void write_file(std::string const& path, void const* p, std::size_t n)
{
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(static_cast<char const*>(p), std::streamsize(n));
        if (!f) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); std::exit(1); }
}

// a file mapped read-only, followed by zeros (a line is read in pieces that may run past its end), kept mapped by an
// entry in `keep`. random: no read-ahead, as Fathom asks for its files (a fault reads the one page)
// SL_ARENA=4k or 2m: files are not mapped but copied into one region of anonymous memory, on 4 KiB pages or (asked
// for with MADV_HUGEPAGE) on 2 MiB pages. SL_ARENA_DAT=1: only the data files, the indexes and grammars stay mapped.
// Files are opened by one thread. arena_report() says how much of the region the kernel did put on 2 MiB pages.
struct Arena { std::uint8_t* base = nullptr; std::size_t used = 0, span = 0; int mode = 0; bool dat_only = false; AnonymousMemory mem; };
inline Arena& arena()
{
        static Arena A = [] {
                Arena a;
                char const* const e = std::getenv("SL_ARENA");
                if (!e) return a;
                a.mode = std::string(e) == "2m" ? 2 : 1;
                a.dat_only = std::getenv("SL_ARENA_DAT") != nullptr;
                a.span = std::size_t(std::getenv("SL_ARENA_GB") ? std::atoi(std::getenv("SL_ARENA_GB")) : 8) << 30;
                auto m = AnonymousMemory::allocate(a.span, { .noreserve = true, .pages = a.mode == 2 ? PageHint::huge : PageHint::base });
                if (!m) { std::fprintf(stderr, "arena: %s\n", m.error().c_str()); std::exit(1); }
                a.mem = std::move(*m);
                a.base = a.mem.data();
                return a;
        }();
        return A;
}

inline void arena_report()
{
        Arena const& A = arena();
        if (!A.mode) return;
        std::FILE* const f = std::fopen("/proc/self/smaps", "r");
        if (!f) return;
        char line[512];
        unsigned long long lo, hi, huge = 0, rss = 0, v;
        bool in = false;
        while (std::fgets(line, sizeof line, f)) {
                if (std::sscanf(line, "%llx-%llx ", &lo, &hi) == 2 && std::strchr(line, '-') < std::strchr(line, ' ')) in = lo >= reinterpret_cast<std::uintptr_t>(A.base) && hi <= reinterpret_cast<std::uintptr_t>(A.base) + A.span;
                else if (in && std::sscanf(line, "AnonHugePages: %llu kB", &v) == 1) huge += v;
                else if (in && std::sscanf(line, "Rss: %llu kB", &v) == 1) rss += v;
        }
        std::fclose(f);
        std::fprintf(stderr, "arena %s%s: %.1f MiB used, %.1f MiB resident, %.1f MiB on 2 MiB pages\n", A.mode == 2 ? "2m" : "4k", A.dat_only ? " (data only)" : "",
                     double(A.used) / 1048576.0, double(rss) / 1024.0, double(huge) / 1024.0);
}

inline std::uint8_t const* map_file(std::string const& path, std::size_t& size, std::vector<MappedFile>& keep, bool random = false)
{
        if (Arena& A = arena(); A.mode && (random || !A.dat_only)) {
                std::ifstream f(path, std::ios::binary | std::ios::ate);
                if (!f) { std::fprintf(stderr, "cannot open %s\n", path.c_str()); std::exit(1); }
                size = std::size_t(f.tellg());
                std::size_t const need = xstd::align_up(size, 4096) + 4096;
                if (A.used + need > A.span) { std::fprintf(stderr, "arena: full (SL_ARENA_GB)\n"); std::exit(1); }
                std::uint8_t* const p = A.base + A.used;
                A.used += need;
                f.seekg(0);
                if (!f.read(reinterpret_cast<char*>(p), std::streamsize(size))) { std::fprintf(stderr, "cannot read %s\n", path.c_str()); std::exit(1); }
                return p;
        }
        auto f = MappedFile::open(path);
        if (!f) { std::fprintf(stderr, "%s\n", f.error().c_str()); std::exit(1); }
        if (random) f->advise_random(0);
        size = f->size();
        keep.push_back(std::move(*f));
        return keep.back().data();
}

using Manifest = std::map<std::string, std::string>;
inline Manifest read_manifest(std::string const& path)
{
        Manifest m;
        std::ifstream f(path);
        for (std::string k, v; f >> k && std::getline(f, v);) m[k] = v.empty() ? v : v.substr(1);
        return m;
}

// ---- the table as probed

struct Table {
        std::uint64_t positions = 0;
        std::uint32_t num_pages = 0;
        std::uint64_t const* pri = nullptr;
        std::uint64_t const* top = nullptr;
        std::uint8_t const* dat = nullptr;
        std::uint32_t const* len = nullptr;
        std::uint16_t const* left = nullptr;
        std::uint16_t const* right = nullptr;
        std::uint8_t const* val = nullptr;
        std::uint16_t const* val12 = nullptr;
        std::uint64_t hbase[40] = {};
        std::uint16_t hoffset[40] = {};
        unsigned min_len = 0;
        int (*fn)(Table const&, std::uint64_t) = nullptr;
        // the same lookup in three steps, so that a caller can overlap the memory fetches of several lookups (see Token)
        void (*prep)(Table const&, std::uint64_t, struct Token&) = nullptr;
        void (*locate)(Table const&, struct Token&) = nullptr;
        int (*read)(Table const&, struct Token&) = nullptr;
        // the grammar as the descent reads it (built when the table is opened; see runtime_grammar): a word per symbol
        std::vector<std::uint64_t> rule2, rule3, rule_e;
        std::vector<std::uint32_t> lenf;                        // form f: a symbol's positions (bits 0..18), uniform (bit 19), its value (20..31)
        bool scan_tags = false;                                 // form f, lines of fixed-width codes
        std::vector<std::uint32_t> len16p;                      // scan e: positions less one in 16 bits, two symbols per word
        std::vector<std::uint16_t> len16;                       // scan f: positions less one
        bool short_lengths = false;                             // no symbol covers more than 65,536 positions
        int (*descend)(Table const&, unsigned, std::uint32_t) = nullptr;
        bool is_const = false;
        int const_value = 0;
        unsigned C = 64, W = 0;
        Header H = Header::counts16;
        Grammar g;
        Manifest man;
        std::vector<MappedFile> files;                          // the files the pointers above point into (open_table)
};

constexpr std::size_t TOP = 512;

// the page of index x; t: x's position within the page (below 2^31)
inline std::uint8_t const* find_page(Table const& T, std::size_t x, std::uint32_t& t)
{
        std::size_t const ntop = (std::size_t(T.num_pages) + TOP - 1) / TOP;
        std::size_t const g = std::size_t(std::upper_bound(T.top, T.top + ntop, x) - T.top) - 1;         // top[0] = 0 <= x
        std::size_t const lo = g * TOP, hi = std::min<std::size_t>(lo + TOP, T.num_pages);
        std::size_t const b = std::size_t(std::upper_bound(T.pri + lo, T.pri + hi, x) - T.pri) - 1;
        t = std::uint32_t(x - T.pri[b]);
        return T.dat + b * 4096;
}

// counts16: the line of position t of the page; t becomes the position within the line
inline std::size_t line_counts16(std::uint8_t const* page, std::uint32_t& t)
{
        std::size_t g = 0;
#if defined(__AVX2__)
        for (;; g += 8) {                                       // 8 lines at a time, then the line
                __m256i const v = _mm256_add_epi32(_mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<__m128i const*>(page + 2 * g))), _mm256_set1_epi32(1));
                __m128i s = _mm_add_epi32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
                s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4e));
                s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xb1));
                std::uint32_t const sum = std::uint32_t(_mm_cvtsi128_si32(s));
                if (t < sum) break;
                t -= sum;
        }
#endif
        for (;; ++g) {
                std::uint16_t c;
                std::memcpy(&c, page + 2 * g, 2);
                if (t <= c) return g;
                t -= std::uint32_t(c) + 1;
        }
}

// counts24: the same with 3-byte counts
inline std::size_t line_counts24(std::uint8_t const* page, std::uint32_t& t)
{
        for (std::size_t g = 0;; ++g) {
                std::uint32_t c = 0;
                std::memcpy(&c, page + 3 * g, 3);
                if (t <= c) return g;
                t -= c + 1;
        }
}

// totals32: 60 running totals and 4 meta slots
inline std::size_t line_totals32(std::uint8_t const* page, std::uint32_t& t)
{
        unsigned not_above = 0;                                 // the totals not above t (compared as signed, as AVX2 does)
#if defined(__AVX2__)
        __m256i const r = _mm256_set1_epi32(int(t));
        for (unsigned k = 0; k < 8; ++k) {
                __m256i const h = _mm256_loadu_si256(reinterpret_cast<__m256i const*>(page + 32 * k));
                unsigned m = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(h, r))));
                if (k == 7) m |= 0xf0;                          // the meta slots
                not_above += unsigned(std::popcount(~m & 0xffu));
        }
#else
        for (unsigned k = 0; k < 60; ++k) {                     // not the 4 meta slots
                std::int32_t h;
                std::memcpy(&h, page + 4 * k, 4);
                not_above += h <= std::int32_t(t);
        }
#endif
        std::size_t const j = not_above - 1;
        std::uint32_t before;
        std::memcpy(&before, page + 4 * j, 4);
        t -= before;
        return j;
}

// eliasfano: byte 0 the header lines, byte 1 the low bits L, byte 2 the lines n; n low parts of L bits; the upper bits
inline std::size_t line_eliasfano(std::uint8_t const* page, std::uint32_t& t, std::size_t& hdr_lines)
{
        hdr_lines = page[0];
        unsigned const L = page[1], n = page[2];
        std::uint8_t const* const low = page + 3;
        std::uint8_t const* const up = low + (std::size_t(n) * L + 7) / 8;
        std::uint32_t const hi = t >> L, mask = (std::uint32_t(1) << L) - 1, lo = t & mask;
        auto const word = [&](std::size_t w) { std::uint64_t x; std::memcpy(&x, up + 8 * w, 8); return x; };
        auto const low_of = [&](std::size_t k) { std::uint64_t x; std::memcpy(&x, low + k * L / 8, 8); return std::uint32_t(x >> (k * L % 8)) & mask; };
        std::size_t start = 0;                                  // the bit at which bucket hi starts: after zero number hi - 1
        if (hi != 0) {
                std::size_t w = 0;
                std::uint64_t z = ~word(0);
                std::uint32_t r = hi;
                for (std::uint32_t c; (c = std::uint32_t(std::popcount(z))) < r; z = ~word(++w)) r -= c;
                start = w * 64 + std::size_t(select_one(z, r)) + 1;
        }
        std::size_t i = start - hi, bit = start;                // the lines before the bucket
        std::uint32_t high = hi;
        bool found = false;
        while (i < n && (word(bit / 64) >> (bit % 64) & 1) && low_of(i) <= lo) { found = true; ++i; ++bit; }
        if (!found) {                                           // the last line before the bucket: back over the zeros
                std::size_t const e = start - 1;
                std::size_t w = e / 64;
                std::uint64_t ones = word(w) & ((std::uint64_t(1) << (e % 64)) - 1);
                while (ones == 0) ones = word(--w);
                high = std::uint32_t(w * 64 + 63 - std::size_t(std::countl_zero(ones)) - (i - 1));
        }
        --i;
        t -= high << L | low_of(i);
        return i;
}

// the symbol holding position rel of a line of W-bit codes (code k at bit W k); rel becomes the position in the symbol
template<int W>
inline unsigned code_at(std::uint8_t const* c, unsigned k)
{
        std::uint16_t w;
        std::memcpy(&w, c + std::size_t(W) * k / 8, 2);
        return unsigned(w >> (W * k % 8)) & ((1u << W) - 1);
}

template<int W, std::size_t CODES>
inline unsigned code_in_line(std::uint32_t const* len, std::uint8_t const* c, std::uint32_t& rel)
{
#if !defined(__AVX2__)
        for (unsigned k = 0;; ++k) {                            // a code at a time
                unsigned const s = code_at<W>(c, k);
                if (rel < len[s]) return s;
                rel -= len[s];
        }
#else
        // 8 codes are W bytes: 4 per half, each taken from the two bytes it lies in and shifted down
        __m256i const pick = W == 12 ? _mm256_setr_epi8(0, 1, -1, -1, 1, 2, -1, -1, 3, 4, -1, -1, 4, 5, -1, -1, 0, 1, -1, -1, 1, 2, -1, -1, 3, 4, -1, -1, 4, 5, -1, -1)
                                     : _mm256_setr_epi8(0, 1, -1, -1, 1, 2, -1, -1, 2, 3, -1, -1, 3, 4, -1, -1, 0, 1, -1, -1, 1, 2, -1, -1, 2, 3, -1, -1, 3, 4, -1, -1);
        __m256i const shift = W == 12 ? _mm256_setr_epi32(0, 4, 0, 4, 0, 4, 0, 4) : _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);
        __m256i const mask = _mm256_set1_epi32((1 << W) - 1);
        __m256i const lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
        for (unsigned g = 0;; g += 8) {
                std::uint8_t const* const q = c + std::size_t(W) * (g / 8);
                __m256i const raw = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128(reinterpret_cast<__m128i const*>(q))),
                                                            _mm_loadu_si128(reinterpret_cast<__m128i const*>(q + W / 2)), 1);
                __m256i idx = _mm256_and_si256(_mm256_srlv_epi32(_mm256_shuffle_epi8(raw, pick), shift), mask);
                if (g + 8 > CODES) idx = _mm256_and_si256(idx, _mm256_cmpgt_epi32(_mm256_set1_epi32(int(CODES - g)), lane));   // past the line's codes
                __m256i sum = _mm256_i32gather_epi32(reinterpret_cast<int const*>(len), idx, 4);
                sum = _mm256_add_epi32(sum, _mm256_slli_si256(sum, 4));
                sum = _mm256_add_epi32(sum, _mm256_slli_si256(sum, 8));
                __m128i const low_total = _mm_shuffle_epi32(_mm256_castsi256_si128(sum), 0xff);
                sum = _mm256_add_epi32(sum, _mm256_inserti128_si256(_mm256_setzero_si256(), low_total, 1));
                unsigned const above = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(sum, _mm256_set1_epi32(int(rel))))));
                alignas(32) std::uint32_t t[8], x[8];
                _mm256_store_si256(reinterpret_cast<__m256i*>(t), sum);
                if (above != 0) {
                        unsigned const k = unsigned(std::countr_zero(above));
                        _mm256_store_si256(reinterpret_cast<__m256i*>(x), idx);
                        rel -= k ? t[k - 1] : 0;
                        return x[k];
                }
                rel -= t[7];
        }
#endif
}

// form f: the same over the length array with tags; `entry` becomes the symbol's whole entry
template<int W, std::size_t CODES>
inline unsigned code_in_line_tagged(std::uint32_t const* lenf, std::uint8_t const* c, std::uint32_t& rel, std::uint32_t& entry)
{
#if !defined(__AVX2__)
        for (unsigned k = 0;; ++k) {
                unsigned const s = code_at<W>(c, k);
                std::uint32_t const n = lenf[s] & ((std::uint32_t(1) << 19) - 1);
                if (rel < n) { entry = lenf[s]; return s; }
                rel -= n;
        }
#else
        __m256i const pick = W == 12 ? _mm256_setr_epi8(0, 1, -1, -1, 1, 2, -1, -1, 3, 4, -1, -1, 4, 5, -1, -1, 0, 1, -1, -1, 1, 2, -1, -1, 3, 4, -1, -1, 4, 5, -1, -1)
                                     : _mm256_setr_epi8(0, 1, -1, -1, 1, 2, -1, -1, 2, 3, -1, -1, 3, 4, -1, -1, 0, 1, -1, -1, 1, 2, -1, -1, 2, 3, -1, -1, 3, 4, -1, -1);
        __m256i const shift = W == 12 ? _mm256_setr_epi32(0, 4, 0, 4, 0, 4, 0, 4) : _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);
        __m256i const mask = _mm256_set1_epi32((1 << W) - 1);
        __m256i const lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
        __m256i const positions = _mm256_set1_epi32((1 << 19) - 1);
        for (unsigned g = 0;; g += 8) {
                std::uint8_t const* const q = c + std::size_t(W) * (g / 8);
                __m256i const raw = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128(reinterpret_cast<__m128i const*>(q))),
                                                            _mm_loadu_si128(reinterpret_cast<__m128i const*>(q + W / 2)), 1);
                __m256i idx = _mm256_and_si256(_mm256_srlv_epi32(_mm256_shuffle_epi8(raw, pick), shift), mask);
                if (g + 8 > CODES) idx = _mm256_and_si256(idx, _mm256_cmpgt_epi32(_mm256_set1_epi32(int(CODES - g)), lane));
                __m256i const got = _mm256_i32gather_epi32(reinterpret_cast<int const*>(lenf), idx, 4);
                __m256i sum = _mm256_and_si256(got, positions);
                sum = _mm256_add_epi32(sum, _mm256_slli_si256(sum, 4));
                sum = _mm256_add_epi32(sum, _mm256_slli_si256(sum, 8));
                __m128i const low_total = _mm_shuffle_epi32(_mm256_castsi256_si128(sum), 0xff);
                sum = _mm256_add_epi32(sum, _mm256_inserti128_si256(_mm256_setzero_si256(), low_total, 1));
                unsigned const above = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(sum, _mm256_set1_epi32(int(rel))))));
                alignas(32) std::uint32_t t[8], x[8], e[8];
                _mm256_store_si256(reinterpret_cast<__m256i*>(t), sum);
                if (above != 0) {
                        unsigned const k = unsigned(std::countr_zero(above));
                        _mm256_store_si256(reinterpret_cast<__m256i*>(x), idx);
                        _mm256_store_si256(reinterpret_cast<__m256i*>(e), got);
                        rel -= k ? t[k - 1] : 0;
                        entry = e[k];
                        return x[k];
                }
                rel -= t[7];
        }
#endif
}

// ---- the scan of a line of W-bit codes in other forms, for measurement (SL_SCAN=a|b|c|d|e|f|stats; default a, the
// function above). All return the symbol that holds position rel and leave in rel the position within it.
//   b   the lengths of the whole line are gathered first (the loads do not wait for one another), then searched
//   c   as b, but only a total per group of 8 is formed, and the prefix sum only in the group that holds the position
//   d   plain loads, one code at a time, stopping at the symbol
//   e   as a with the lengths in 16 bits, two per word (half the table)
//   f   as d with the lengths in 16 bits
// Without AVX2, b, c and e are a.
#if defined(__AVX2__)
template<int W, std::size_t CODES>
inline __m256i unpack8(std::uint8_t const* c, unsigned g)
{
        __m256i const pick = W == 12 ? _mm256_setr_epi8(0, 1, -1, -1, 1, 2, -1, -1, 3, 4, -1, -1, 4, 5, -1, -1, 0, 1, -1, -1, 1, 2, -1, -1, 3, 4, -1, -1, 4, 5, -1, -1)
                                     : _mm256_setr_epi8(0, 1, -1, -1, 1, 2, -1, -1, 2, 3, -1, -1, 3, 4, -1, -1, 0, 1, -1, -1, 1, 2, -1, -1, 2, 3, -1, -1, 3, 4, -1, -1);
        __m256i const shift = W == 12 ? _mm256_setr_epi32(0, 4, 0, 4, 0, 4, 0, 4) : _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);
        std::uint8_t const* const q = c + std::size_t(W) * (g / 8);
        __m256i const raw = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128(reinterpret_cast<__m128i const*>(q))),
                                                    _mm_loadu_si128(reinterpret_cast<__m128i const*>(q + W / 2)), 1);
        __m256i idx = _mm256_and_si256(_mm256_srlv_epi32(_mm256_shuffle_epi8(raw, pick), shift), _mm256_set1_epi32((1 << W) - 1));
        if (g + 8 > CODES) idx = _mm256_and_si256(idx, _mm256_cmpgt_epi32(_mm256_set1_epi32(int(CODES - g)), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7)));
        return idx;
}

inline __m256i prefix8(__m256i sum)
{
        sum = _mm256_add_epi32(sum, _mm256_slli_si256(sum, 4));
        sum = _mm256_add_epi32(sum, _mm256_slli_si256(sum, 8));
        __m128i const low_total = _mm_shuffle_epi32(_mm256_castsi256_si128(sum), 0xff);
        return _mm256_add_epi32(sum, _mm256_inserti128_si256(_mm256_setzero_si256(), low_total, 1));
}

// the symbol of lane k of idx; rel less the positions before it within the group (t: the group's prefix sums)
inline unsigned pick_lane(__m256i idx, __m256i sums, unsigned above, std::uint32_t& rel)
{
        alignas(32) std::uint32_t t[8], x[8];
        _mm256_store_si256(reinterpret_cast<__m256i*>(t), sums);
        _mm256_store_si256(reinterpret_cast<__m256i*>(x), idx);
        unsigned const k = unsigned(std::countr_zero(above));
        rel -= k ? t[k - 1] : 0;
        return x[k];
}

template<int W, std::size_t CODES>
inline unsigned scan_b(std::uint32_t const* len, std::uint8_t const* c, std::uint32_t& rel)
{
        constexpr unsigned G = unsigned((CODES + 7) / 8);
        __m256i idx[G], got[G];
        for (unsigned i = 0; i < G; ++i) { idx[i] = unpack8<W, CODES>(c, 8 * i); got[i] = _mm256_i32gather_epi32(reinterpret_cast<int const*>(len), idx[i], 4); }
        for (unsigned i = 0;; ++i) {
                __m256i const sums = prefix8(got[i]);
                unsigned const above = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(sums, _mm256_set1_epi32(int(rel))))));
                if (above != 0) return pick_lane(idx[i], sums, above, rel);
                rel -= std::uint32_t(_mm256_extract_epi32(sums, 7));
        }
}

template<int W, std::size_t CODES>
inline unsigned scan_c(std::uint32_t const* len, std::uint8_t const* c, std::uint32_t& rel)
{
        constexpr unsigned G = unsigned((CODES + 7) / 8);
        __m256i idx[G], got[G];
        std::uint32_t total[G];
        for (unsigned i = 0; i < G; ++i) {
                idx[i] = unpack8<W, CODES>(c, 8 * i);
                got[i] = _mm256_i32gather_epi32(reinterpret_cast<int const*>(len), idx[i], 4);
                __m128i h = _mm_add_epi32(_mm256_castsi256_si128(got[i]), _mm256_extracti128_si256(got[i], 1));
                h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4e));
                h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xb1));
                total[i] = std::uint32_t(_mm_cvtsi128_si32(h));
        }
        unsigned i = 0;
        while (rel >= total[i]) rel -= total[i++];
        __m256i const sums = prefix8(got[i]);
        unsigned const above = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(sums, _mm256_set1_epi32(int(rel))))));
        return pick_lane(idx[i], sums, above, rel);
}
#endif

template<int W, std::size_t CODES>
inline unsigned scan_d(std::uint32_t const* len, std::uint8_t const* c, std::uint32_t& rel)
{
        for (unsigned k = 0;; ++k) {
                unsigned const s = code_at<W>(c, k);
                std::uint32_t const n = len[s];
                if (rel < n) return s;
                rel -= n;
        }
}

#if defined(__AVX2__)
template<int W, std::size_t CODES>
inline unsigned scan_e(std::uint32_t const* packed, std::uint8_t const* c, std::uint32_t& rel)
{
        for (unsigned g = 0;; g += 8) {
                __m256i const idx = unpack8<W, CODES>(c, g);
                __m256i const words = _mm256_i32gather_epi32(reinterpret_cast<int const*>(packed), _mm256_srli_epi32(idx, 1), 4);
                __m256i const shifts = _mm256_slli_epi32(_mm256_and_si256(idx, _mm256_set1_epi32(1)), 4);
                __m256i const lens = _mm256_add_epi32(_mm256_and_si256(_mm256_srlv_epi32(words, shifts), _mm256_set1_epi32(0xffff)), _mm256_set1_epi32(1));
                __m256i const sums = prefix8(lens);
                unsigned const above = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(sums, _mm256_set1_epi32(int(rel))))));
                if (above != 0) return pick_lane(idx, sums, above, rel);
                rel -= std::uint32_t(_mm256_extract_epi32(sums, 7));
        }
}
#endif

template<int W, std::size_t CODES>
inline unsigned scan_f(std::uint16_t const* len16, std::uint8_t const* c, std::uint32_t& rel)
{
        for (unsigned k = 0;; ++k) {
                unsigned const s = code_at<W>(c, k);
                std::uint32_t const n = std::uint32_t(len16[s]) + 1;
                if (rel < n) return s;
                rel -= n;
        }
}

// SL_SCAN=stats: where in its line the symbol sits
struct ScanStats { std::atomic<std::uint64_t> at[64]{}; };
inline ScanStats g_scan_stats;
inline void print_scan_stats()
{
        std::uint64_t n = 0, sum = 0;
        for (unsigned k = 0; k < 64; ++k) { n += g_scan_stats.at[k].load(); sum += g_scan_stats.at[k].load() * (k + 1); }
        std::fprintf(stderr, "line scan, %llu lookups: symbols inspected on average %.2f; share by group of 8:", (unsigned long long)n, double(sum) / double(std::max<std::uint64_t>(1, n)));
        for (unsigned g = 0; g < 48; g += 8) { std::uint64_t m = 0; for (unsigned k = g; k < g + 8; ++k) m += g_scan_stats.at[k].load(); std::fprintf(stderr, " %.1f%%", 100.0 * double(m) / double(std::max<std::uint64_t>(1, n))); }
        std::fprintf(stderr, "; the first symbol %.1f%%\n", 100.0 * double(g_scan_stats.at[0].load()) / double(std::max<std::uint64_t>(1, n)));
}

inline char scan_mode()
{
        static char const m = [] {
                char const* e = std::getenv("SL_SCAN");
                char const c = !e ? 'a' : std::string(e) == "stats" ? 's' : e[0];
                if (c == 's') std::atexit(&print_scan_stats);
                return c;
        }();
        return m;
}

template<int W, std::size_t CODES>
inline unsigned scan_line(Table const& T, std::uint8_t const* c, std::uint32_t& rel)
{
        switch (scan_mode()) {
#if defined(__AVX2__)
        case 'b': return scan_b<W, CODES>(T.len, c, rel);
        case 'c': return scan_c<W, CODES>(T.len, c, rel);
        case 'e': if (T.short_lengths) return scan_e<W, CODES>(T.len16p.data(), c, rel); break;
#endif
        case 'd': return scan_d<W, CODES>(T.len, c, rel);
        case 'f': if (T.short_lengths) return scan_f<W, CODES>(T.len16.data(), c, rel); break;
        case 's': {
                for (unsigned k = 0;; ++k) {
                        unsigned const s = code_at<W>(c, k);
                        if (rel < T.len[s]) { ++g_scan_stats.at[std::min(k, 63u)]; return s; }
                        rel -= T.len[s];
                }
        }
        default: break;
        }
        return code_in_line<W, CODES>(T.len, c, rel);
}

// the same for a line of Huffman codes (most significant bit first), decoded as Fathom decodes a block
inline unsigned huff_in_line(Table const& T, std::uint8_t const* ptr, std::uint32_t& rel)
{
        std::uint64_t code;
        std::memcpy(&code, ptr, 8);
        code = std::byteswap(code);
        ptr += 8;
        unsigned bit_cnt = 0;
        for (;;) {
                unsigned l = T.min_len;
                while (code < T.hbase[l]) ++l;
                unsigned const sym = unsigned(T.hoffset[l]) + unsigned((code - T.hbase[l]) >> (64 - l));
                std::uint32_t const n = T.len[sym];
                if (rel < n) return sym;
                rel -= n;
                code <<= l;
                bit_cnt += l;
                if (bit_cnt >= 32) {
                        bit_cnt -= 32;
                        std::uint32_t x;
                        std::memcpy(&x, ptr, 4);
                        ptr += 4;
                        code |= std::uint64_t(std::byteswap(x)) << bit_cnt;
                }
        }
}

// ---- the descent from a symbol to the value of one of its positions, in six forms (SL_DESCENT=a|b|c|d|e|f|stats;
// default c, which has nearly all of the gain and is the simplest). The files are the same for all: the words below are made from the grammar when a table is opened.
//   a   separate arrays: left, right, len
//   b   one word per symbol: bit 63 a terminal (then the value in bits 0..11); else left (bits 0..11), right (12..23),
//       the left child's positions (24..55)
//   c   as b, and bit 63 also for a symbol that expands to one value only: the descent ends there
//   e   as c, and the parent knows which of its children are uniform and then holds their value in place of their
//       number, so a walk that steps into a uniform child ends without reading it. Bits 0..31 the left child's
//       positions, 32..43 the left child or its value, 44..55 the right child or its value, 61 the right child is
//       uniform, 62 the left child is, 63 the symbol itself is (its value in bits 0..11)
//   f   as e, and the length array that the scan of a line gathers from also says whether a symbol is uniform and
//       with which value: such a lookup reads no rule word at all (lines of fixed-width codes)
//   d   as c with one child folded in: bit 62 clear: three children (0..11, 12..23, 24..35) and the positions before
//       the second (36..47) and before the third (48..59); bit 62 set: two children and the first boundary. Only while
//       no symbol covers more than 4,096 positions (else as c)
inline int descend_a(Table const& T, unsigned s, std::uint32_t rel)
{
        while (T.len[s] != 1) {
                unsigned const a = T.left[s];
                std::uint32_t const n = T.len[a];
                if (rel < n) s = a;
                else { rel -= n; s = T.right[s]; }
        }
        return T.val12[s];
}

inline int descend_2(Table const& T, unsigned s, std::uint32_t rel)        // b and c: the words differ, not the walk
{
        std::uint64_t const* const rule = T.rule2.data();
        for (;;) {
                std::uint64_t const e = rule[s];
                if (e >> 63) return int(e & 0xfff);
                std::uint32_t const n = std::uint32_t(e >> 24);
                if (rel < n) s = unsigned(e & 0xfff);
                else { rel -= n; s = unsigned(e >> 12 & 0xfff); }
        }
}

inline int descend_3(Table const& T, unsigned s, std::uint32_t rel)
{
        std::uint64_t const* const rule = T.rule3.data();
        for (;;) {
                std::uint64_t const e = rule[s];
                if (e >> 63) return int(e & 0xfff);
                std::uint32_t const b1 = std::uint32_t(e >> 36 & 0xfff), b2 = std::uint32_t(e >> 48 & 0xfff);
                if (rel < b1) s = unsigned(e & 0xfff);
                else if ((e >> 62 & 1) || rel < b2) { rel -= b1; s = unsigned(e >> 12 & 0xfff); }
                else { rel -= b2; s = unsigned(e >> 24 & 0xfff); }
        }
}

inline int descend_e(Table const& T, unsigned s, std::uint32_t rel)
{
        std::uint64_t const* const rule = T.rule_e.data();
        for (;;) {
                std::uint64_t const e = rule[s];
                if (e >> 63) return int(e & 0xfff);
                std::uint32_t const n = std::uint32_t(e);
                if (rel < n) {
                        if (e >> 62 & 1) return int(e >> 32 & 0xfff);
                        s = unsigned(e >> 32 & 0xfff);
                } else {
                        if (e >> 61 & 1) return int(e >> 44 & 0xfff);
                        rel -= n; s = unsigned(e >> 44 & 0xfff);
                }
        }
}

// counts for SL_DESCENT=stats: per probe, the words each form reads, and where a uniform symbol ends the walk
struct DescentStats { std::atomic<std::uint64_t> probes{ 0 }, loads_a{ 0 }, loads_b{ 0 }, loads_c{ 0 }, loads_d{ 0 }, loads_e{ 0 }, loads_f{ 0 }, top_uniform{ 0 }, top_terminal{ 0 }, uniform_below{ 0 }, depth[40]{}; };
inline DescentStats g_descent_stats;

inline int descend_stats(Table const& T, unsigned s0, std::uint32_t rel0)
{
        DescentStats& d = g_descent_stats;
        ++d.probes;
        unsigned s = s0; std::uint32_t rel = rel0; unsigned depth = 0;
        while (T.len[s] != 1) { unsigned const a = T.left[s]; if (rel < T.len[a]) s = a; else { rel -= T.len[a]; s = T.right[s]; } ++depth; }
        d.loads_a += depth + 1; d.loads_b += depth + 1; ++d.depth[std::min(depth, 39u)];
        int const value = T.val12[s];
        // c: words read until a tagged one
        s = s0; rel = rel0; unsigned n = 1;
        for (std::uint64_t e; !((e = T.rule2[s]) >> 63); ++n) { std::uint32_t const m = std::uint32_t(e >> 24); if (rel < m) s = unsigned(e & 0xfff); else { rel -= m; s = unsigned(e >> 12 & 0xfff); } }
        d.loads_c += n;
        if (T.len[s0] == 1) ++d.top_terminal; else if (n == 1) ++d.top_uniform; else if (T.len[s] != 1) ++d.uniform_below;
        s = s0; rel = rel0; n = 1;
        for (std::uint64_t e; !((e = T.rule3[s]) >> 63); ++n) {
                std::uint32_t const b1 = std::uint32_t(e >> 36 & 0xfff), b2 = std::uint32_t(e >> 48 & 0xfff);
                if (rel < b1) s = unsigned(e & 0xfff); else if ((e >> 62 & 1) || rel < b2) { rel -= b1; s = unsigned(e >> 12 & 0xfff); } else { rel -= b2; s = unsigned(e >> 24 & 0xfff); }
        }
        d.loads_d += n;
        s = s0; rel = rel0; n = 0;
        for (;;) {
                std::uint64_t const e = T.rule_e[s];
                ++n;
                if (e >> 63) break;
                std::uint32_t const m = std::uint32_t(e);
                if (rel < m) { if (e >> 62 & 1) break; s = unsigned(e >> 32 & 0xfff); } else { if (e >> 61 & 1) break; rel -= m; s = unsigned(e >> 44 & 0xfff); }
        }
        d.loads_e += n;
        d.loads_f += (T.rule_e[s0] >> 63) ? 0 : n;
        return value;
}

inline void print_descent_stats()
{
        DescentStats const& d = g_descent_stats;
        double const p = double(std::max<std::uint64_t>(1, d.probes.load()));
        std::fprintf(stderr, "descent, %llu lookups: words read per lookup: a %.3f, b %.3f, c %.3f, d %.3f, e %.3f, f %.3f; the line's symbol is a terminal %.2f %%, a uniform symbol %.2f %%; the walk ends on a uniform symbol below it %.2f %%; rules walked (a):",
                     (unsigned long long)d.probes.load(), double(d.loads_a.load()) / p, double(d.loads_b.load()) / p, double(d.loads_c.load()) / p, double(d.loads_d.load()) / p, double(d.loads_e.load()) / p, double(d.loads_f.load()) / p,
                     100.0 * double(d.top_terminal.load()) / p, 100.0 * double(d.top_uniform.load()) / p, 100.0 * double(d.uniform_below.load()) / p);
        for (int k = 0; k < 40; ++k) if (d.depth[k].load()) std::fprintf(stderr, " %d: %.1f%%", k, 100.0 * double(d.depth[k].load()) / p);
        std::fprintf(stderr, "\n");
}

inline char descent_mode()
{
        static char const m = [] { char const* e = std::getenv("SL_DESCENT"); return !e ? 'c' : std::string(e) == "stats" ? 's' : e[0]; }();
        return m;
}

// the words of forms b, c and d from the grammar
inline void runtime_grammar(Table& T)
{
        Grammar const& g = T.g;
        unsigned const n = g.nsym;
        char const mode = descent_mode();
        if (mode == 's') { static bool const once = (std::atexit(&print_descent_stats), true); (void)once; }
        bool const tag_uniform = mode != 'b';
        constexpr std::uint16_t MIXED = 0xffff;
        std::vector<std::uint16_t> uni(n, MIXED);               // the one value a symbol expands to
        std::uint32_t longest = 1;
        // children have smaller numbers or not: resolve by length (a child is shorter than its parent)
        std::vector<unsigned> order(n);
        for (unsigned s = 0; s < n; ++s) { order[s] = s; longest = std::max(longest, g.len[s]); }
        std::sort(order.begin(), order.end(), [&](unsigned a, unsigned b) { return g.len[a] < g.len[b]; });
        for (unsigned s : order) uni[s] = g.len[s] == 1 ? g.val12[s] : uni[g.left[s]] == uni[g.right[s]] ? uni[g.left[s]] : MIXED;
        auto const tagged = [&](unsigned s) { return g.len[s] == 1 || (tag_uniform && uni[s] != MIXED); };
        std::uint64_t const TAG = std::uint64_t(1) << 63, TWO = std::uint64_t(1) << 62;
        T.rule2.assign(n, 0);
        for (unsigned s = 0; s < n; ++s)
                T.rule2[s] = tagged(s) ? TAG | uni[s] : std::uint64_t(g.left[s]) | std::uint64_t(g.right[s]) << 12 | std::uint64_t(g.len[g.left[s]]) << 24;
        bool const three = longest <= 4096;
        T.rule3.assign(n, 0);
        for (unsigned s = 0; s < n && three; ++s) {
                if (tagged(s)) { T.rule3[s] = TAG | uni[s]; continue; }
                unsigned const l = g.left[s], rr = g.right[s];
                bool const fl = !tagged(l), fr = !tagged(rr);
                if (!fl && !fr) { T.rule3[s] = TWO | l | std::uint64_t(rr) << 12 | std::uint64_t(g.len[l]) << 36; continue; }
                if (fl && (!fr || g.len[l] >= g.len[rr]))        // the left child's children, then the right child
                        T.rule3[s] = std::uint64_t(g.left[l]) | std::uint64_t(g.right[l]) << 12 | std::uint64_t(rr) << 24 | std::uint64_t(g.len[g.left[l]]) << 36 | std::uint64_t(g.len[l]) << 48;
                else                                            // the left child, then the right child's children
                        T.rule3[s] = std::uint64_t(l) | std::uint64_t(g.left[rr]) << 12 | std::uint64_t(g.right[rr]) << 24 | std::uint64_t(g.len[l]) << 36 | std::uint64_t(g.len[l] + g.len[g.left[rr]]) << 48;
        }
        T.rule_e.assign(n, 0);
        for (unsigned s = 0; s < n; ++s) {
                if (tagged(s)) { T.rule_e[s] = TAG | uni[s]; continue; }
                unsigned const l = g.left[s], rr = g.right[s];
                T.rule_e[s] = std::uint64_t(g.len[l]) | std::uint64_t(tagged(l) ? uni[l] : l) << 32 | std::uint64_t(tagged(rr) ? uni[rr] : rr) << 44
                            | std::uint64_t(tagged(l)) << 62 | std::uint64_t(tagged(rr)) << 61;
        }
        T.scan_tags = mode == 'f' && longest < (1u << 19);
        T.lenf.assign(n, 0);
        for (unsigned s = 0; s < n && longest < (1u << 19); ++s) T.lenf[s] = g.len[s] | (tagged(s) ? 1u << 19 | std::uint32_t(uni[s]) << 20 : 0);
        T.short_lengths = longest <= 65536;
        T.len16.assign(n, 0); T.len16p.assign((n + 2) / 2, 0);
        for (unsigned s = 0; s < n && T.short_lengths; ++s) { T.len16[s] = std::uint16_t(g.len[s] - 1); T.len16p[s / 2] |= std::uint32_t(g.len[s] - 1) << (16 * (s & 1)); }
        if (mode == 'e' || mode == 'f') { T.descend = &descend_e; return; }
        T.descend = mode == 's' ? (three ? &descend_stats : &descend_a) : mode == 'd' && three ? &descend_3 : mode == 'a' ? &descend_a : &descend_2;
        if (mode == 's' && !three) { T.rule3 = T.rule2; }
}

// SL_STAGE=0..5 cuts a lookup short, to see by differences where its time goes: 0 nothing, 1 after the search in
// index 1 (top), 2 after index 0 (pri), 3 after the block header, 4 after the line scan; 5 (default) the whole lookup.
// The value returned by a cut lookup is not the table's
inline int lookup_stage()
{
        static int const s = std::getenv("SL_STAGE") ? std::atoi(std::getenv("SL_STAGE")) : 5;
        return s;
}

template<class L>
int probe(Table const& T, std::uint64_t x)
{
        int const stage = lookup_stage();
        if (stage < 2) {
                if (stage == 0) return int(x & 1);
                std::size_t const ntop = (std::size_t(T.num_pages) + TOP - 1) / TOP;
                return int((std::upper_bound(T.top, T.top + ntop, x) - T.top) & 1);
        }
        std::uint32_t t;
        std::uint8_t const* const page = find_page(T, x, t);
        if (stage == 2) return int(t & 1) + int(reinterpret_cast<std::uintptr_t>(page) >> 12 & 1);
        std::size_t hdr = L::HDR_LINES;
        std::size_t const j = L::H == Header::counts16 ? line_counts16(page, t) : L::H == Header::counts24 ? line_counts24(page, t) : L::H == Header::totals32 ? line_totals32(page, t) : line_eliasfano(page, t, hdr);
        std::uint8_t const* const line = page + (hdr + j) * L::C;
        if (stage == 3) return int(j & 1) + int(t & 1);
        if (L::W != 0 && T.scan_tags) {
                std::uint32_t entry;
                unsigned const s = code_in_line_tagged<L::W ? L::W : 12, L::W ? L::CODES : 42>(T.lenf.data(), line, t, entry);
                if (entry >> 19 & 1) return int(entry >> 20);
                return descend_e(T, s, t);
        }
        unsigned const s = L::W ? scan_line<L::W ? L::W : 12, L::W ? L::CODES : 42>(T, line, t) : huff_in_line(T, line, t);
        if (stage == 4) return int(s & 1) + int(t & 1);
        return T.descend(T, s, t);
}

inline int probe_const(Table const& T, std::uint64_t) { return T.const_value; }

// ---- a lookup in three steps. Each step ends by asking for the memory the next one reads, so a caller that has
// several lookups to do runs step 1 for all, then step 2 for all, then step 3: the fetches overlap.
//   prep     the index searches; asks for the block's header
//   locate   the header's prefix sum; asks for the line
//   read     the line scan and the descent
struct Token { std::uint8_t const* page = nullptr; std::uint8_t const* line = nullptr; std::uint32_t t = 0; };

template<class L>
void prep_step(Table const& T, std::uint64_t x, Token& k)
{
        k.page = find_page(T, x, k.t);
        for (std::size_t h = 0; h < L::HDR_LINES; ++h) prefetch_line(k.page + 64 * h);
}

template<class L>
void locate_step(Table const&, Token& k)
{
        std::size_t hdr = L::HDR_LINES;
        std::size_t const j = L::H == Header::counts16 ? line_counts16(k.page, k.t) : L::H == Header::counts24 ? line_counts24(k.page, k.t) : L::H == Header::totals32 ? line_totals32(k.page, k.t) : line_eliasfano(k.page, k.t, hdr);
        k.line = k.page + (hdr + j) * L::C;
        prefetch_line(k.line);
}

template<class L>
int read_step(Table const& T, Token& k)
{
        unsigned const s = L::W ? code_in_line<L::W ? L::W : 12, L::W ? L::CODES : 42>(T.len, k.line, k.t) : huff_in_line(T, k.line, k.t);
        return T.descend(T, s, k.t);
}

inline void prep_const(Table const&, std::uint64_t, Token&) {}
inline void locate_const(Table const&, Token&) {}
inline int read_const(Table const& T, Token&) { return T.const_value; }

template<class L> int (*probe_fn())(Table const&, std::uint64_t);
template<class L>
bool bind_steps(Table& T)
{
        if (T.fn != probe_fn<L>()) return false;
        T.prep = &prep_step<L>; T.locate = &locate_step<L>; T.read = &read_step<L>;
        return true;
}

// ---- the converter

struct Stats {
        std::uint64_t code_bits = 0, symbols = 0, lines = 0, pages = 0, split_symbols = 0;         // split: a symbol without a Huffman code, written as its children
        std::uint64_t dat = 0, header = 0, pri = 0, top = 0, grammar = 0, hdr3 = 0, hdr4 = 0, positions = 0;
        std::uint64_t total() const { return dat + pri + top + grammar; }
        std::uint64_t index() const { return header + pri + top; }
        std::uint64_t padding() const { return dat - header - (code_bits + 7) / 8; }
};

struct Line { std::array<std::uint8_t, 64> b{}; std::uint32_t pos = 0, n = 0, bits = 0; };

// The Elias-Fano header of n lines with the given starts, into `out` (hdr_lines * 64 bytes); false if it does not fit.
// The upper bits have a bucket for every high part up to that of the page's last position (not only of the last
// line's start), so that a lookup anywhere in the last line finds its bucket.
inline bool ef_header(std::vector<std::uint32_t> const& starts, std::uint32_t total, std::size_t hdr_lines, std::uint8_t* out)
{
        std::size_t const n = starts.size(), room = hdr_lines * 64 - 7;
        std::uint32_t const last = total - 1;
        unsigned bestL = 0;
        std::size_t best = ~std::size_t(0);
        for (unsigned L = 0; L <= 31; ++L) {
                std::size_t const bytes = (n * L + 7) / 8 + (n + (last >> L) + 1 + 7) / 8;
                if (bytes < best) { best = bytes; bestL = L; }
        }
        if (best > room) return false;
        unsigned const L = bestL;
        out[0] = std::uint8_t(hdr_lines); out[1] = std::uint8_t(L); out[2] = std::uint8_t(n);
        std::uint8_t* const low = out + 3;
        std::uint8_t* const up = low + (n * L + 7) / 8;
        for (std::size_t i = 0; i < n; ++i) {
                std::uint64_t const lo = starts[i] & ((std::uint32_t(1) << L) - 1);
                for (unsigned k = 0; k < L; ++k) if (lo >> k & 1) low[(i * L + k) / 8] |= std::uint8_t(1u << ((i * L + k) % 8));
                std::size_t const bit = (starts[i] >> L) + i;
                up[bit / 8] |= std::uint8_t(1u << (bit % 8));
        }
        return true;
}

// a converted sub-table in memory: the sections that `convert` writes as files and package.hpp puts into one file
struct Packed {
        Stats st;
        Manifest man;
        bool is_const = false;
        int const_value = 0;
        unsigned C = 64, W = 0;
        Header H = Header::counts16;
        std::uint64_t positions = 0;
        std::size_t last_page_bytes = 4096;                     // the header and the lines in use of the last page
        std::vector<std::uint8_t> dat, gra, huf;
        std::vector<std::uint64_t> pri, top;
};

template<class L>
Packed build(Source const& S, std::string const& variant)
{
        Packed P;
        Stats& st = P.st;
        Manifest& man = P.man;
        P.C = unsigned(L::C); P.W = unsigned(L::W); P.H = L::H;
        man["variant"] = variant; man["table"] = S.name; man["subtable"] = std::to_string(S.k); man["tb_size"] = std::to_string(S.tb_size);
        man["line_bytes"] = std::to_string(L::C); man["code_bits"] = std::to_string(L::W);
        man["header"] = L::H == Header::counts16 ? "counts16" : L::H == Header::counts24 ? "counts24" : L::H == Header::totals32 ? "totals32" : "eliasfano";
        if (S.is_const) {
                man["const"] = std::to_string(S.const_value);
                P.is_const = true; P.const_value = S.const_value;
                st.grammar = 2;
                return P;
        }
        Grammar const& g = S.g;
        // 1. lines
        std::vector<Line> lines;
        Line cur;
        auto const close = [&] {
                if (cur.n == 0) return;
                if (L::W) cur.b[L::C - 1] = std::uint8_t(cur.n);
                st.code_bits += cur.bits;
                lines.push_back(cur);
                cur = Line{};
        };
        auto const put = [&](unsigned s) {
                std::uint32_t const bits = L::W ? std::uint32_t(L::W) : std::uint32_t(S.h.length(s));
                bool const full = L::W ? cur.n == L::CODES : cur.bits + bits > 8 * L::C;
                if (cur.n != 0 && (full || std::size_t(cur.pos) + g.len[s] > L::LINE_CAP)) close();
                if (g.len[s] > L::LINE_CAP) { std::fprintf(stderr, "a symbol of %u positions does not fit a line\n", g.len[s]); std::exit(1); }
                if (L::W) {
                        std::size_t const at = std::size_t(L::W) * cur.n;
                        std::uint16_t w;
                        std::memcpy(&w, cur.b.data() + at / 8, 2);
                        w = std::uint16_t(w | s << (at % 8));
                        std::memcpy(cur.b.data() + at / 8, &w, 2);
                } else {
                        std::uint64_t const cw = S.h.code(s, int(bits));
                        for (std::uint32_t k = 0; k < bits; ++k)
                                if (cw >> (bits - 1 - k) & 1) cur.b[(cur.bits + k) / 8] |= std::uint8_t(0x80u >> ((cur.bits + k) % 8));
                }
                cur.bits += bits; cur.pos += g.len[s]; ++cur.n;
                ++st.symbols;
        };
        std::vector<unsigned> stack;
        for (std::uint16_t s0 : S.seq) {
                stack.push_back(s0);
                while (!stack.empty()) {
                        unsigned const s = stack.back();
                        stack.pop_back();
                        bool const coded = L::W != 0 || S.h.has_code(s);       // b: a symbol that occurs only inside others has no Huffman code
                        if (!coded && g.len[s] == 1) { std::fprintf(stderr, "%s: a value without a Huffman code\n", S.id().c_str()); std::exit(1); }
                        if (coded) {
                                put(s);
                                st.positions += g.len[s];
                        } else {                                // no code: its children instead
                                ++st.split_symbols;
                                stack.push_back(g.right[s]);
                                stack.push_back(g.left[s]);
                        }
                }
        }
        close();
        if (st.positions < S.tb_size) { std::fprintf(stderr, "%s: the symbols cover %llu of %llu positions\n", S.id().c_str(), (unsigned long long)st.positions, (unsigned long long)S.tb_size); std::exit(1); }
        st.lines = lines.size();
        // 2. pages
        std::vector<std::uint8_t> dat;
        std::vector<std::uint64_t> pri;
        std::size_t page_start = 0;
        for (std::size_t i = 0; i < lines.size();) {
                std::size_t const avail = lines.size() - i;
                std::array<std::uint8_t, 4096> page{};
                std::size_t n = 0, hdr = L::HDR_LINES;
                if (L::H == Header::eliasfano) {
                        for (;; ++hdr) {
                                if (hdr > L::MAX_HDR_LINES) { std::fprintf(stderr, "eliasfano: a page header does not fit\n"); std::exit(1); }
                                n = std::min(avail, L::LINES - hdr);
                                std::vector<std::uint32_t> starts(n);
                                std::uint32_t p = 0;
                                for (std::size_t j = 0; j < n; ++j) { starts[j] = p; p += lines[i + j].pos; }
                                std::fill(page.begin(), page.begin() + 256, std::uint8_t(0));
                                if (ef_header(starts, p, hdr, page.data())) break;
                        }
                        st.hdr3 += hdr == 3; st.hdr4 += hdr == 4;
                } else {
                        n = std::min(avail, L::DATA_LINES);
                        std::uint32_t p = 0;
                        for (std::size_t j = 0; j < L::DATA_LINES; ++j) {
                                if (L::H == Header::counts16) {
                                        std::uint16_t const c = j < n ? std::uint16_t(lines[i + j].pos - 1) : std::uint16_t(0);
                                        std::memcpy(page.data() + 2 * j, &c, 2);
                                } else if (L::H == Header::counts24) {
                                        std::uint32_t const c = j < n ? lines[i + j].pos - 1 : 0;
                                        std::memcpy(page.data() + 3 * j, &c, 3);
                                } else {
                                        std::uint32_t const c = j < n ? p : 0x7fffffffu;
                                        std::memcpy(page.data() + 4 * j, &c, 4);
                                }
                                if (j < n) p += lines[i + j].pos;
                        }
                }
                P.last_page_bytes = (hdr + n) * L::C;
                std::size_t page_positions = 0;
                for (std::size_t j = 0; j < n; ++j) {
                        std::memcpy(page.data() + (hdr + j) * L::C, lines[i + j].b.data(), L::C);
                        page_positions += lines[i + j].pos;
                }
                if (page_positions >= (std::size_t(1) << 31)) { std::fprintf(stderr, "a page of 2^31 positions or more\n"); std::exit(1); }
                std::uint32_t const crc = crc32c(page.data(), 4096);            // with the 4 CRC bytes zero
                std::memcpy(page.data() + hdr * L::C - 4, &crc, 4);
                dat.insert(dat.end(), page.begin(), page.end());
                pri.push_back(page_start);
                st.header += hdr * L::C;
                page_start += page_positions;
                i += n;
        }
        std::uint32_t const num_pages = std::uint32_t(pri.size());
        std::vector<std::uint64_t> top((pri.size() + TOP - 1) / TOP);
        for (std::size_t k = 0; k < top.size(); ++k) top[k] = pri[k * TOP];
        // 3. the sections
        {
                P.gra.resize(4 + g.sympat.size());
                std::uint32_t const n = g.nsym;
                std::memcpy(P.gra.data(), &n, 4);
                std::memcpy(P.gra.data() + 4, g.sympat.data(), g.sympat.size());
                st.grammar = P.gra.size();
        }
        if (L::W == 0) {
                P.huf.resize(2);
                P.huf[0] = std::uint8_t(S.h.min_len); P.huf[1] = std::uint8_t(S.h.max_len);
                for (int l = S.h.min_len; l <= S.h.max_len; ++l) {
                        std::size_t const at = P.huf.size();
                        P.huf.resize(at + 10);
                        std::memcpy(P.huf.data() + at, &S.h.offset[l], 2);
                        std::memcpy(P.huf.data() + at + 2, &S.h.base[l], 8);
                }
                st.grammar += P.huf.size();
        }
        st.pages = num_pages;
        st.dat = dat.size(); st.pri = 8 * pri.size(); st.top = 8 * top.size();
        man["positions"] = std::to_string(st.positions); man["pages"] = std::to_string(num_pages);
        man["symbols"] = std::to_string(g.nsym); man["codes"] = std::to_string(st.symbols); man["code_bits_total"] = std::to_string(st.code_bits);
        man["dat_bytes"] = std::to_string(st.dat); man["pri_bytes"] = std::to_string(st.pri); man["top_bytes"] = std::to_string(st.top);
        man["grammar_bytes"] = std::to_string(st.grammar); man["header_bytes"] = std::to_string(st.header);
        man["dat_crc32c"] = std::to_string(crc32c(dat.data(), dat.size()));
        P.positions = st.positions;
        P.dat = std::move(dat); P.pri = std::move(pri); P.top = std::move(top);
        return P;
}

// the same as files: <prefix>.dat, .pri, .top, .gra, .huf and the manifest .man
template<class L>
Stats convert(Source const& S, std::string const& prefix, std::string const& variant)
{
        Packed const P = build<L>(S, variant);
        std::ostringstream o;
        for (auto const& [k, v] : P.man) o << k << ' ' << v << '\n';
        write_file(prefix + ".man", o.str().data(), o.str().size());
        if (P.is_const) return P.st;
        write_file(prefix + ".dat", P.dat.data(), P.dat.size());
        write_file(prefix + ".pri", P.pri.data(), 8 * P.pri.size());
        write_file(prefix + ".top", P.top.data(), 8 * P.top.size());
        write_file(prefix + ".gra", P.gra.data(), P.gra.size());
        if (L::W == 0) write_file(prefix + ".huf", P.huf.data(), P.huf.size());
        return P.st;
}

// ---- opening a table, with the checks of the prompt

template<class L> int (*probe_fn())(Table const&, std::uint64_t) { return &probe<L>; }

// validate = false skips the checks that read all of pri (a cold-cache timing run must not warm the index by opening)
// the sections of a sub-table in memory (mapped files, or the parts of a package)
struct Parts {
        bool is_const = false;
        int const_value = 0;
        unsigned C = 64, W = 0;
        Header H = Header::counts16;
        std::uint64_t positions = 0;
        std::uint8_t const* dat = nullptr; std::size_t n_dat = 0;              // the last page may stop after its last line
        std::uint64_t const* pri = nullptr; std::size_t n_pri = 0;             // sizes in bytes
        std::uint64_t const* top = nullptr; std::size_t n_top = 0;
        std::uint8_t const* gra = nullptr; std::size_t n_gra = 0;
        std::uint8_t const* huf = nullptr;
};

// validate = false skips the checks that read all of pri (a cold-cache timing run must not warm the index by opening)
inline bool open_parts(Parts const& P, Table& T, std::string const& name, std::string* why = nullptr, bool validate = true)
{
        auto const fail = [&](char const* m) { if (why) *why = name + ": " + m; return false; };
        if (P.is_const) { T.is_const = true; T.const_value = P.const_value; T.fn = &probe_const; T.prep = &prep_const; T.locate = &locate_const; T.read = &read_const; return true; }
        T.C = P.C; T.W = P.W; T.H = P.H; T.positions = P.positions;
        T.dat = P.dat; T.pri = P.pri; T.top = P.top;
        T.num_pages = std::uint32_t((P.n_dat + 4095) / 4096);
        if (P.n_dat == 0 || P.n_pri != 8 * std::size_t(T.num_pages) || P.n_top != 8 * ((std::size_t(T.num_pages) + TOP - 1) / TOP)) return fail("section sizes disagree");
        if (T.pri[0] != 0) return fail("the first page does not start at 0");
        for (std::uint32_t b = 1; validate && b < T.num_pages; ++b)
                if (T.pri[b] <= T.pri[b - 1] || T.pri[b] - T.pri[b - 1] >= (std::uint64_t(1) << 31) || T.pri[b] >= T.positions) return fail("pri not increasing");
        for (std::size_t k = 0; validate && k < P.n_top / 8; ++k) if (T.top[k] != T.pri[k * TOP]) return fail("top disagrees with pri");
        std::uint32_t nsym;
        std::memcpy(&nsym, P.gra, 4);
        if (P.n_gra != 4 + 3 * std::size_t(nsym)) return fail("grammar size");
        T.g = grammar_from_sympat(P.gra + 4, nsym);
        T.len = T.g.len.data(); T.left = T.g.left.data(); T.right = T.g.right.data(); T.val = T.g.val.data(); T.val12 = T.g.val12.data();
        runtime_grammar(T);
        if (T.W == 0) {
                std::uint8_t const* const huf = P.huf;
                T.min_len = huf[0];
                for (unsigned l = huf[0], at = 2; l <= huf[1]; ++l, at += 10) { std::memcpy(&T.hoffset[l], huf + at, 2); std::memcpy(&T.hbase[l], huf + at + 2, 8); }
                T.fn = T.C == 64 ? (T.H == Header::counts24 ? probe_fn<LB64_24>() : probe_fn<LB64>()) : T.C == 32 ? probe_fn<LB32>() : T.C == 16 ? probe_fn<LB16>() : nullptr;
        } else if (T.W == 12)
                T.fn = T.H == Header::counts16 ? probe_fn<LC0>() : T.H == Header::counts24 ? probe_fn<LC3>() : T.H == Header::totals32 ? probe_fn<LC1>() : probe_fn<LC2>();
        else if (T.W == 10)
                T.fn = T.H == Header::counts16 ? probe_fn<LC0_10>() : T.H == Header::totals32 ? probe_fn<LC1_10>() : probe_fn<LC2_10>();
        if (!T.fn) return fail("no lookup for this layout");
        (void)(bind_steps<LB64>(T) || bind_steps<LB64_24>(T) || bind_steps<LB32>(T) || bind_steps<LB16>(T) || bind_steps<LC0>(T) || bind_steps<LC3>(T) || bind_steps<LC1>(T)
               || bind_steps<LC2>(T) || bind_steps<LC0_10>(T) || bind_steps<LC1_10>(T) || bind_steps<LC2_10>(T));
        return true;
}

// a sub-table written as files by `convert`
inline bool open_table(std::string const& prefix, Table& T, std::string* why = nullptr, bool validate = true)
{
        auto const fail = [&](char const* m) { if (why) *why = prefix + ": " + m; return false; };
        T.man = read_manifest(prefix + ".man");
        if (T.man.empty()) return fail("no manifest");
        Parts P;
        if (T.man.count("const")) { P.is_const = true; P.const_value = std::stoi(T.man["const"]); return open_parts(P, T, prefix, why, validate); }
        P.C = unsigned(std::stoul(T.man["line_bytes"])); P.W = unsigned(std::stoul(T.man["code_bits"]));
        P.H = T.man["header"] == "counts16" ? Header::counts16 : T.man["header"] == "counts24" ? Header::counts24 : T.man["header"] == "totals32" ? Header::totals32 : Header::eliasfano;
        P.positions = std::stoull(T.man["positions"]);
        P.dat = map_file(prefix + ".dat", P.n_dat, T.files, true);
        P.pri = reinterpret_cast<std::uint64_t const*>(map_file(prefix + ".pri", P.n_pri, T.files));
        P.top = reinterpret_cast<std::uint64_t const*>(map_file(prefix + ".top", P.n_top, T.files));
        P.gra = map_file(prefix + ".gra", P.n_gra, T.files);
        if (P.n_dat % 4096) return fail("file sizes disagree");
        if (P.W == 0) { std::size_t n_huf; P.huf = map_file(prefix + ".huf", n_huf, T.files); }
        return open_parts(P, T, prefix, why, validate);
}

// ---- every value in order, read through the page headers (the sequential check); false on an inconsistency

// sink(values, n, first index) is called per page and returns false to stop
template<class Sink>
bool decode_pages(Table const& T, Sink sink, std::string* why = nullptr)
{
        auto const fail = [&](std::string const& m) { if (why) *why = m; return false; };
        std::vector<std::uint8_t> out;
        std::size_t done = 0;
        std::size_t const lines = 4096 / T.C;
        std::size_t const fixed_hdr = T.H == Header::counts16 ? header_lines(lines, T.C, 2, 2) : T.H == Header::counts24 ? header_lines(lines, T.C, 3, 2) : header_lines(lines, T.C, 4, 4);
        std::vector<unsigned> stack;
        auto const expand = [&](unsigned s0) {
                stack.push_back(s0);
                while (!stack.empty()) {
                        unsigned const s = stack.back();
                        stack.pop_back();
                        if (T.len[s] == 1) { out.push_back(T.val[s]); continue; }
                        stack.push_back(T.right[s]); stack.push_back(T.left[s]);
                }
        };
        {
                for (std::uint32_t b = 0; b < T.num_pages; ++b) {
                        std::uint8_t const* const page = T.dat + std::size_t(b) * 4096;
                        std::size_t const total = (b + 1 < T.num_pages ? T.pri[b + 1] : T.positions) - T.pri[b];
                        if (done != T.pri[b]) return fail("pri disagrees with the pages before it");
                        std::size_t hdr = fixed_hdr;
                        std::vector<std::size_t> starts;                // of each line, then the total
                        if (T.H == Header::counts16) {
                                for (std::size_t j = 0, p = 0; p < total; ++j) { std::uint16_t c; std::memcpy(&c, page + 2 * j, 2); starts.push_back(p); p += std::size_t(c) + 1; }
                        } else if (T.H == Header::counts24) {
                                for (std::size_t j = 0, p = 0; p < total; ++j) { std::uint32_t c = 0; std::memcpy(&c, page + 3 * j, 3); starts.push_back(p); p += std::size_t(c) + 1; }
                        } else if (T.H == Header::totals32) {
                                for (std::size_t j = 0; j < 60; ++j) { std::uint32_t c; std::memcpy(&c, page + 4 * j, 4); if (c == 0x7fffffffu) break; starts.push_back(c); }
                        } else {
                                hdr = page[0];
                                unsigned const Lb = page[1], n = page[2];
                                std::uint8_t const* const low = page + 3;
                                std::uint8_t const* const up = low + (std::size_t(n) * Lb + 7) / 8;
                                for (std::size_t i = 0, bit = 0; i < n; ++bit) {
                                        if (!(up[bit / 8] >> (bit % 8) & 1)) continue;
                                        std::uint64_t x; std::memcpy(&x, low + i * Lb / 8, 8);
                                        starts.push_back(((bit - i) << Lb) | (std::uint32_t(x >> (i * Lb % 8)) & ((std::uint32_t(1) << Lb) - 1)));
                                        ++i;
                                }
                        }
                        starts.push_back(total);
                        std::uint32_t stored, zero = 0;
                        std::memcpy(&stored, page + hdr * T.C - 4, 4);
                        std::array<std::uint8_t, 4096> copy;
                        std::memcpy(copy.data(), page, 4096);
                        std::memcpy(copy.data() + hdr * T.C - 4, &zero, 4);
                        if (crc32c(copy.data(), 4096) != stored) return fail("page CRC");
                        for (std::size_t j = 0; j + 1 < starts.size(); ++j) {
                                if (starts[j + 1] <= starts[j]) return fail("line starts not increasing");
                                std::uint8_t const* const line = page + (hdr + j) * T.C;
                                std::size_t const want = out.size() + (starts[j + 1] - starts[j]);
                                if (T.W) {
                                        unsigned const n = line[T.C - 1];
                                        for (unsigned k = 0; k < n; ++k) {
                                                std::uint16_t w; std::memcpy(&w, line + std::size_t(T.W) * k / 8, 2);
                                                expand(unsigned(w >> (T.W * k % 8)) & ((1u << T.W) - 1));
                                        }
                                } else {
                                        std::size_t bit = 0;
                                        while (out.size() < want) {
                                                std::uint64_t code = 0;
                                                for (unsigned k = 0; k < 64; ++k) { std::size_t const a = bit + k; code = code << 1 | (a < 8 * T.C ? (line[a / 8] >> (7 - a % 8) & 1) : 0); }
                                                unsigned l = T.min_len;
                                                while (code < T.hbase[l]) ++l;
                                                expand(unsigned(T.hoffset[l]) + unsigned((code - T.hbase[l]) >> (64 - l)));
                                                bit += l;
                                        }
                                }
                                if (out.size() != want) return fail("a line does not hold the positions its header says");
                        }
                        if (!sink(out.data(), out.size(), done)) return fail("the values differ");
                        done += out.size();
                        out.clear();
                }
        }
        if (done != T.positions) return fail("positions");
        return true;
}

inline bool decode_all(Table const& T, std::vector<std::uint8_t>& all, std::string* why = nullptr)
{
        all.clear();
        all.reserve(T.positions);
        return decode_pages(T, [&](std::uint8_t const* v, std::size_t n, std::size_t) { all.insert(all.end(), v, v + n); return true; }, why);
}

}       // namespace sl
