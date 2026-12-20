//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Test of src/positional_file.hpp
//   g++-14 -std=c++23 -O2 src/positional_file_test.cpp -ltbb -o positional_file_test && ./positional_file_test [dir]

#include "positional_file.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <execution>
#include <filesystem>
#include <numeric>
#include <random>
#include <vector>

static std::atomic<int> failures{ 0 };
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static std::size_t files_in(std::filesystem::path const& dir)
{
        return std::size_t(std::distance(std::filesystem::directory_iterator(dir), std::filesystem::directory_iterator()));
}

int main(int argc, char** argv)
{
        namespace fs = std::filesystem;
        fs::path const dir = (argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path()) / "positional_file_test";
        fs::remove_all(dir);
        fs::create_directories(dir);

        {       // create: write at offsets (with a hole), read back, resize, truncate on re-create
                auto f = PositionalFile::create(dir / "a");
                CHECK(f.has_value());
                std::vector<std::uint8_t> x(3 << 20);
                std::iota(x.begin(), x.end(), std::uint8_t(7));
                CHECK(f->write_at(x.data(), x.size(), 5000));
                CHECK(fs::file_size(dir / "a") == 5000 + x.size());
                std::vector<std::uint8_t> y(x.size() + 5000, 0xff);
                CHECK(f->read_at(y.data(), y.size(), 0));
                CHECK(std::all_of(y.begin(), y.begin() + 5000, [](auto b) { return b == 0; }));
                CHECK(std::equal(x.begin(), x.end(), y.begin() + 5000));
                CHECK(!f->read_at(y.data(), 10, 5000 + x.size() - 5));       // past the end
                CHECK(f->resize(100));
                CHECK(fs::file_size(dir / "a") == 100);
                CHECK(f->resize(1 << 20));
                std::uint8_t z[16];
                CHECK(f->read_at(z, 16, (1 << 20) - 16) && std::all_of(z, z + 16, [](auto b) { return b == 0; }));
                PositionalFile g = std::move(*f);                           // moves
                CHECK(g && !*f);
                CHECK(g.write_at("abc", 3, 0));
                auto h = PositionalFile::create(dir / "a");
                CHECK(h && fs::file_size(dir / "a") == 0);
        }
        CHECK(!PositionalFile::create(dir / "no" / "such" / "dir").has_value());

        {       // writes and reads from many threads at once, each at its own offsets
                auto f = PositionalFile::create(dir / "b");
                CHECK(f.has_value());
                std::size_t const blocks = 4096, size = 4096;
                std::vector<std::size_t> id(blocks);
                std::iota(id.begin(), id.end(), 0);
                std::shuffle(id.begin(), id.end(), std::mt19937(1));
                std::for_each(std::execution::par, id.begin(), id.end(), [&](std::size_t k) {
                        std::vector<std::uint8_t> b(size, std::uint8_t(k * 31 + 1));
                        CHECK(f->write_at(b.data(), b.size(), k * size));
                });
                std::vector<char> ok(blocks);
                std::for_each(std::execution::par, id.begin(), id.end(), [&](std::size_t k) {
                        std::vector<std::uint8_t> b(size);
                        ok[k] = f->read_at(b.data(), b.size(), k * size) && std::all_of(b.begin(), b.end(), [&](auto v) { return v == std::uint8_t(k * 31 + 1); });
                });
                CHECK(std::all_of(ok.begin(), ok.end(), [](char c) { return c != 0; }));
        }

        {       // scratch: no name stays behind, several at once get different files
                fs::path const s = dir / "scratch";
                fs::create_directories(s);
                auto a = PositionalFile::scratch(s, "snap");
                auto b = PositionalFile::scratch(s, "snap");
                CHECK(a && b);
#ifndef _WIN32
                CHECK(files_in(s) == 0);                                    // unlinked at once
#endif
                CHECK(a->write_at("first", 5, 0) && b->write_at("other", 5, 0));
                char r[5];
                CHECK(a->read_at(r, 5, 0) && std::string(r, 5) == "first");
                *a = PositionalFile(); *b = PositionalFile();
                CHECK(files_in(s) == 0);                                    // gone when closed
                CHECK(!PositionalFile::scratch(dir / "missing", "snap").has_value());
        }

        {       // ReadBackFile: zeros, writes visible through data() at once, removed on destruction
                fs::path const p = dir / "groups-wtm";
                std::size_t const n = (5 << 20) + 123;
                {
                        auto r = ReadBackFile::create(p, n);
                        CHECK(r.has_value() && r->size() == n && fs::file_size(p) == n);
                        CHECK(std::all_of(r->data(), r->data() + n, [](auto b) { return b == 0; }));
                        std::mt19937_64 g(2);
                        std::vector<std::uint8_t> mirror(n, 0);
                        for (int i = 0; i < 200; ++i) {
                                std::size_t const off = g() % n, len = std::min<std::size_t>(g() % 70000, n - off);
                                std::vector<std::uint8_t> b(len);
                                for (auto& x : b) x = std::uint8_t(g());
                                CHECK(r->write_at(b.data(), len, off));
                                std::copy(b.begin(), b.end(), mirror.begin() + std::ptrdiff_t(off));
                                CHECK(std::equal(mirror.begin(), mirror.end(), r->data()));
                        }
                        CHECK(!r->write_at("x", 2, n - 1));                 // past the end
                        ReadBackFile m = std::move(*r);
                        CHECK(m.data() && !r->data() && std::equal(mirror.begin(), mirror.end(), m.data()));
                        CHECK(fs::exists(p));
                        *r = std::move(m);
                        CHECK(r->data() && fs::exists(p));
                }
                CHECK(!fs::exists(p));
                {
                        auto e = ReadBackFile::create(dir / "empty", 0);
                        CHECK(e.has_value() && e->size() == 0);
                }
                CHECK(!fs::exists(dir / "empty"));
                CHECK(!ReadBackFile::create(dir / "no" / "such", 10).has_value());
        }

        fs::remove_all(dir);
        std::printf(failures ? "positional_file_test: %d FAILED\n" : "positional_file_test: all passed\n", failures.load());
        return failures ? 1 : 0;
}
