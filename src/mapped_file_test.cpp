//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Test of mapped_file.hpp: the contents and the zero tail of mapped files of sizes around page boundaries, the hints,
// moves, failures, and anonymous memory that reads as zero and takes memory only where written. On Linux also that
// the file is mapped (not copied), that every mapping is released, and that untouched pages are not resident.
//
// build: g++-14 -std=c++23 -O2 src/mapped_file_test.cpp -o mapped_file_test
//        x86_64-w64-mingw32-g++-posix -std=c++23 -O2 -static src/mapped_file_test.cpp -o mapped_file_test.exe
// usage: mapped_file_test <scratch directory>

#include "mapped_file.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, std::string const& what)
{
        if (!ok) { ++failures; std::cerr << "FAIL: " << what << '\n'; }
}

#ifdef __linux__
std::size_t mappings()          // the number of mappings of the process
{
        std::ifstream f("/proc/self/maps");
        return std::size_t(std::count(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>(), '\n'));
}

bool mapped_from(std::filesystem::path const& path)
{
        std::ifstream f("/proc/self/maps");
        for (std::string line; std::getline(f, line);) if (line.ends_with(std::filesystem::canonical(path).string())) return true;
        return false;
}

std::size_t resident()          // bytes
{
        std::ifstream f("/proc/self/statm");
        std::size_t pages, r;
        f >> pages >> r;
        return r * mapped_file_detail::page_size();
}
#endif

}       // namespace

int main(int argc, char* argv[])
{
        if (argc < 2) { std::cerr << "usage: mapped_file_test <scratch directory>\n"; return 2; }
        std::filesystem::path const dir = argv[1];
        std::filesystem::create_directories(dir);
        std::size_t const page = mapped_file_detail::page_size();
        std::cout << "page size " << page << '\n';
#ifdef __linux__
        std::size_t const before = mappings();
#endif

        // contents and zero tail, around the page boundaries
        std::mt19937_64 rng(42);
        std::vector<std::size_t> sizes = { 0, 1, 63, 64, 65 };
        for (std::size_t k : { 1, 2, 3, 4, 16 }) for (std::size_t d : { std::size_t(0), std::size_t(1), std::size_t(8), std::size_t(63), std::size_t(64), std::size_t(65) }) {
                sizes.push_back(k * 4096 - d);
                sizes.push_back(k * 4096 + d);
        }
        sizes.push_back((std::size_t(1) << 20) + 8);
        std::size_t copied = 0;
        for (std::size_t n : sizes) {
                std::vector<std::uint8_t> bytes(n);
                for (auto& b : bytes) b = std::uint8_t(rng() | 1);        // no zeros, so a short read cannot pass
                auto const path = dir / ("f" + std::to_string(n));
                std::ofstream(path, std::ios::binary).write(reinterpret_cast<char const*>(bytes.data()), std::streamsize(n));
                auto const f = MappedFile::open(path);
                if (!f) { check(false, "open " + std::to_string(n) + ": " + f.error()); continue; }
                std::string const at = " (size " + std::to_string(n) + ")";
                check(f->size() == n, "size" + at);
                check(std::equal(bytes.begin(), bytes.end(), f->data()), "contents" + at);
                bool zeros = true;
                for (std::size_t i = 0; i < MappedFile::zero_tail; ++i) zeros &= f->data()[n + i] == 0;
                check(zeros, "zero tail" + at);
                copied += f->copied();
#ifndef _WIN32
                check(!f->copied(), "mapped, not copied" + at);
                check(f->advise_random(0) && f->advise_random(page) && f->advise_random(n), "advise_random" + at);
#endif
                check(f->prefetch(0, n) && f->prefetch(n / 2, n), "prefetch" + at);
#ifdef __linux__
                if (n) check(mapped_from(path), "the file itself is mapped" + at);
#endif
        }
        std::cout << sizes.size() << " sizes, " << copied << " read into memory\n";

        // moves
        {
                auto const path = dir / ("f" + std::to_string(4096 + 8));
                auto a = MappedFile::open(path);
                check(a.has_value(), "open for move");
                std::uint8_t const* const p = a->data();
                MappedFile b = std::move(*a);
                check(a->data() == nullptr && a->size() == 0 && b.data() == p && b.size() == 4096 + 8, "move construction");
                MappedFile c;
                c = std::move(b);
                check(b.data() == nullptr && c.data() == p, "move assignment");
                c = MappedFile::open(dir / "f1").value();
                check(c.size() == 1, "move assignment over a mapping");
        }

        // failure
        {
                auto const f = MappedFile::open(dir / "does-not-exist");
                check(!f && f.error().find("does-not-exist") != std::string::npos, "a missing file fails, naming it");
                if (!f) std::cout << "missing file: " << f.error() << '\n';
        }

        // anonymous memory: zero, writable, resident only where written
        {
                std::size_t const n = std::size_t(1) << 32;
#ifdef __linux__
                std::size_t const r0 = resident();
#endif
                auto m = AnonymousMemory::allocate(n, { .noreserve = true });
                if (!m) check(false, "allocate 4 GiB: " + m.error());
                else {
                        check(m->size() == n, "anonymous size");
                        bool zeros = true;
                        for (std::size_t i = 0; i < n; i += n / 64 + 4093) zeros &= m->data()[i] == 0;
                        check(zeros && m->data()[n - 1] == 0, "anonymous memory reads as zero");
                        for (std::size_t i = 0; i < 16; ++i) m->data()[i * (n / 16)] = std::uint8_t(i + 1);
                        bool written = true;
                        for (std::size_t i = 0; i < 16; ++i) written &= m->data()[i * (n / 16)] == std::uint8_t(i + 1);
                        check(written, "anonymous memory is writable");
#ifdef __linux__
                        std::size_t const grew = resident() - r0;
                        std::cout << "4 GiB allocated, " << grew / 1024 << " KiB resident after reading 64 pages and writing 16\n";
                        check(grew < (std::size_t(64) << 20), "untouched pages are not resident");
#endif
                }
                auto h = AnonymousMemory::allocate((std::size_t(64) << 20) + 5, { .pages = PageHint::huge });
                check(h.has_value() && h->data()[0] == 0 && h->data()[(std::size_t(64) << 20) + 4] == 0, "huge anonymous memory");
#ifdef __linux__
                check(h.has_value() && reinterpret_cast<std::uintptr_t>(h->data()) % (std::size_t(1) << 21) == 0, "huge anonymous memory is 2 MiB aligned");
                for (std::size_t i = 0; h.has_value() && i < h->size(); i += 4096) h->data()[i] = 1;
                {
                        std::ifstream f("/proc/self/smaps");
                        std::size_t kb = 0;
                        for (std::string line; std::getline(f, line);) if (line.starts_with("AnonHugePages:")) kb += std::stoul(line.substr(14));
                        std::cout << "64 MiB huge, written: " << kb / 1024 << " MiB of the process on 2 MiB pages\n";
                }
#endif
                auto b = AnonymousMemory::allocate(std::size_t(8) << 20, { .pages = PageHint::base });
                check(b.has_value() && b->data()[0] == 0, "base-page anonymous memory");
                auto z = AnonymousMemory::allocate(0);
                check(z.has_value() && z->size() == 0, "zero bytes");
                AnonymousMemory moved = std::move(*h);
                check(h->data() == nullptr && moved.size() == (std::size_t(64) << 20) + 5, "anonymous move");
        }

#ifdef __linux__
        {
                std::ifstream f("/proc/self/maps");
                bool any = false;
                for (std::string line; std::getline(f, line);) any |= line.find(std::filesystem::canonical(dir).string()) != std::string::npos;
                check(!any, "no file stays mapped");
        }
#endif
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__)       // the sanitizer maps memory of its own
        check(mappings() == before, "every mapping released (" + std::to_string(before) + " before, " + std::to_string(mappings()) + " after)");
#endif
        std::cout << (failures ? "FAILED" : "passed") << " (" << failures << " failures)\n";
        return failures != 0;
}
