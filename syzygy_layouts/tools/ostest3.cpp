//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Pinning pages of a mapped file (mlock / munlock): cost, and what it does to the number of regions of the mapping.
// usage: ostest3 <file> [limit]     limit: only the cases that fit a small memory limit
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;
static double ns_since(Clock::time_point a) { return std::chrono::duration<double, std::nano>(Clock::now() - a).count(); }
static void report(char const* what, std::vector<double> v, char const* note = "")
{
        if (v.empty()) { std::printf("%-46s no samples %s\n", what, note); return; }
        std::sort(v.begin(), v.end());
        auto const q = [&](double p) { return v[std::min(v.size() - 1, std::size_t(p * double(v.size())))] / 1000.0; };
        std::printf("%-46s n %6zu  p50 %8.2f  p95 %8.2f  p99 %8.2f  p99.9 %8.2f us  %s\n", what, v.size(), q(0.5), q(0.95), q(0.99), q(0.999), note);
}
static std::size_t regions() { std::ifstream f("/proc/self/maps"); std::size_t n = 0; for (std::string l; std::getline(f, l);) ++n; return n; }
static std::string read_line(char const* path) { std::ifstream f(path); std::string s; std::getline(f, s); return s; }

int main(int argc, char** argv)
{
        if (argc < 2) { std::fprintf(stderr, "usage: ostest3 <file> [limit]\n"); return 2; }
        bool const small = argc > 2;
        int const fd = ::open(argv[1], O_RDONLY);
        if (fd < 0) { std::perror("open"); return 1; }
        struct stat st; ::fstat(fd, &st);
        std::size_t const pages = std::size_t(st.st_size) / 4096;
        unsigned char* const m = static_cast<unsigned char*>(::mmap(nullptr, std::size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0));
        ::madvise(m, std::size_t(st.st_size), MADV_RANDOM);
        rlimit rl; ::getrlimit(RLIMIT_MEMLOCK, &rl);
        std::printf("file of %zu pages; RLIMIT_MEMLOCK soft %s, hard %s; vm.max_map_count %s; uid %d; regions at start %zu\n", pages,
                    rl.rlim_cur == RLIM_INFINITY ? "unlimited" : std::to_string(rl.rlim_cur).c_str(), rl.rlim_max == RLIM_INFINITY ? "unlimited" : std::to_string(rl.rlim_max).c_str(),
                    read_line("/proc/sys/vm/max_map_count").c_str(), int(::getuid()), regions());
        auto const read_all = [&] { std::vector<char> b(1 << 20); for (off_t o = 0; ::pread(fd, b.data(), b.size(), o) > 0; o += off_t(b.size())) {} };
        auto const evict = [&] { ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); };
        auto const starts = [&](unsigned seed, std::size_t want, std::size_t run) {     // distinct runs of `run` pages, not adjacent to one another
                std::mt19937_64 rng(seed);
                std::size_t const slots = pages / (2 * run);
                std::vector<std::size_t> s(want);
                for (auto& x : s) x = rng() % slots;
                std::sort(s.begin(), s.end()); s.erase(std::unique(s.begin(), s.end()), s.end());
                std::shuffle(s.begin(), s.end(), rng);
                for (auto& x : s) x *= 2 * run;
                return s;
        };
        auto const pin_all = [&](char const* what, std::vector<std::size_t> const& s, std::size_t run, bool unpin_after) {
                std::vector<double> t(s.size()), u;
                std::size_t failed = 0; int err = 0;
                auto const a0 = Clock::now();
                for (std::size_t k = 0; k < s.size(); ++k) { auto const a = Clock::now(); if (::mlock(m + s[k] * 4096, run * 4096) != 0) { ++failed; err = errno; } t[k] = ns_since(a); }
                double const total = ns_since(a0);
                char note[160]; std::snprintf(note, sizeof note, "(%zu pages each; %.0f pages/s; %zu failed%s%s; regions now %zu)", run, double(s.size() * run) / (total / 1e9), failed, failed ? ": " : "", failed ? std::strerror(err) : "", regions());
                report(what, t, note);
                if (unpin_after) {
                        u.resize(s.size());
                        for (std::size_t k = 0; k < s.size(); ++k) { auto const a = Clock::now(); ::munlock(m + s[k] * 4096, run * 4096); u[k] = ns_since(a); }
                        std::snprintf(note, sizeof note, "(regions now %zu)", regions());
                        report("   unpin the same", u, note);
                }
        };
        std::size_t const n1 = small ? 2000 : 10000;
        read_all();
        pin_all("pin scattered single pages, resident", starts(1, n1, 1), 1, true);
        evict();
        pin_all("pin scattered single pages, absent", starts(2, n1, 1), 1, true);
        read_all();
        pin_all("pin runs of 16 pages (64 KiB), resident", starts(3, small ? 200 : 2000, 16), 16, true);
        evict();
        pin_all("pin runs of 16 pages (64 KiB), absent", starts(4, small ? 200 : 2000, 16), 16, true);
        if (!small) {
                read_all();
                pin_all("pin runs of 512 pages (2 MiB), resident", starts(5, 100, 512), 512, true);
                evict();
                pin_all("pin runs of 512 pages (2 MiB), absent", starts(6, 100, 512), 512, true);
        }
        // pin and unpin repeatedly: do the regions come back together?
        read_all();
        for (int round = 0; round < 3; ++round) {
                auto const s = starts(unsigned(20 + round), small ? 2000 : 10000, 1);
                for (std::size_t x : s) ::mlock(m + x * 4096, 4096);
                std::size_t const after_pin = regions();
                for (std::size_t x : s) ::munlock(m + x * 4096, 4096);
                std::printf("round %d: %zu single pages pinned -> %zu regions; all unpinned -> %zu regions\n", round, s.size(), after_pin, regions());
        }
        if (!small) {   // how many scattered single pages can be pinned at once
                read_all();
                auto const s = starts(30, 60000, 1);
                std::size_t ok = 0; int err = 0;
                for (std::size_t x : s) { if (::mlock(m + x * 4096, 4096) != 0) { err = errno; break; } ++ok; }
                std::printf("scattered single pages pinned at once before a failure: %zu of %zu tried (%s); regions %zu\n", ok, s.size(), ok == s.size() ? "no failure" : std::strerror(err), regions());
                ::munlock(m, std::size_t(st.st_size));
                std::printf("after unpinning the whole mapping in one call: regions %zu\n", regions());
        }
        return 0;
}
