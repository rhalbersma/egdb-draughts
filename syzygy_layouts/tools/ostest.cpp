//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// What the operating system offers a prober that must not wait on storage: the cost and the behaviour of each call,
// on one file, per 4 KiB page at random offsets. Linux. Needs to drop the page cache (root) for the cold cases.
// usage: ostest <file> [pages=20000] [threads=1]
//   mapped, warm            a byte of a page that is mapped and in memory
//   first touch             a byte of a page that is in the page cache but not yet mapped (a minor fault), with and
//                           without MADV_RANDOM
//   mincore                 asking whether one page is resident
//   NOWAIT read, hit        preadv2(RWF_NOWAIT) of a page in the page cache
//   NOWAIT read, miss       the same when it is not: must fail at once with EAGAIN
//   request                 posix_fadvise(WILLNEED) / madvise(MADV_WILLNEED) / readahead() of an absent page: the call
//                           itself, and how long until a NOWAIT read of the page succeeds
//   blocking read           pread of an absent page
//   mapped, absent          a byte of an absent page through the mapping (a major fault)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;
static double ns_since(Clock::time_point a) { return std::chrono::duration<double, std::nano>(Clock::now() - a).count(); }

static void report(char const* what, std::vector<double> v, char const* note = "")
{
        if (v.empty()) { std::printf("%-44s no samples %s\n", what, note); return; }
        std::sort(v.begin(), v.end());
        auto const q = [&](double p) { return v[std::min(v.size() - 1, std::size_t(p * double(v.size())))]; };
        auto const us = [](double ns) { return ns / 1000.0; };
        std::printf("%-44s n %6zu  p50 %9.2f  p95 %9.2f  p99 %9.2f  p99.9 %9.2f  max %10.2f us  %s\n", what, v.size(), us(q(0.5)), us(q(0.95)), us(q(0.99)), us(q(0.999)), us(v.back()), note);
}

static void drop_caches() { ::sync(); if (FILE* f = std::fopen("/proc/sys/vm/drop_caches", "w")) { std::fputs("3\n", f); std::fclose(f); } }
static long majflt() { rusage r; ::getrusage(RUSAGE_THREAD, &r); return r.ru_majflt; }
static long minflt() { rusage r; ::getrusage(RUSAGE_THREAD, &r); return r.ru_minflt; }

int main(int argc, char** argv)
{
        if (argc < 2) { std::fprintf(stderr, "usage: ostest <file> [pages] [threads]\n"); return 2; }
        std::size_t const want = argc > 2 ? std::size_t(std::atoll(argv[2])) : 20000;
        int const threads = argc > 3 ? std::atoi(argv[3]) : 1;
        int const fd = ::open(argv[1], O_RDONLY);
        if (fd < 0) { std::perror("open"); return 1; }
        struct stat st; ::fstat(fd, &st);
        std::size_t const pages = std::size_t(st.st_size) / 4096;
        std::printf("file %s: %zu pages of 4 KiB; %zu sampled per case; %d thread(s)\n", argv[1], pages, want, threads);
        auto const sample = [&](unsigned seed) {                // distinct random pages
                std::mt19937_64 rng(seed);
                std::vector<std::size_t> p(want);
                for (auto& x : p) x = rng() % pages;
                std::sort(p.begin(), p.end()); p.erase(std::unique(p.begin(), p.end()), p.end());
                std::shuffle(p.begin(), p.end(), rng);
                return p;
        };
        auto const whole_file_in = [&] { std::vector<char> b(1 << 20); for (off_t o = 0; ::pread(fd, b.data(), b.size(), o) > 0; o += off_t(b.size())) {} };
        auto const evict = [&] { ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); drop_caches(); };
        auto const map = [&](bool random) {
                void* m = ::mmap(nullptr, std::size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
                if (random) ::madvise(m, std::size_t(st.st_size), MADV_RANDOM);
                return static_cast<unsigned char const*>(m);
        };
        auto const nowait = [&](std::size_t page, char* buf) { iovec v{ buf, 4096 }; return ::preadv2(fd, &v, 1, off_t(page) * 4096, RWF_NOWAIT); };
        volatile unsigned sink = 0;
        char buf[4096];

        {       // the clock itself
                std::vector<double> t(want);
                for (auto& x : t) { auto const a = Clock::now(); x = ns_since(a); }
                report("the clock alone", t);
        }
        // ---- everything in the page cache
        whole_file_in();
        for (bool random : { true, false }) {
                unsigned char const* m = map(random);
                auto const p = sample(1);
                std::vector<double> t(p.size());
                long const f0 = minflt();
                for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); sink = sink + m[p[k] * 4096]; t[k] = ns_since(a); }
                char note[96]; std::snprintf(note, sizeof note, "(%ld minor faults)", minflt() - f0);
                report(random ? "first touch, in page cache, MADV_RANDOM" : "first touch, in page cache, default", t, note);
                for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); sink = sink + m[p[k] * 4096 + 64]; t[k] = ns_since(a); }
                if (random) report("mapped, warm (second touch)", t);
                if (random) {
                        std::vector<unsigned char> vec(1);
                        for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); ::mincore(const_cast<unsigned char*>(m) + p[k] * 4096, 4096, vec.data()); t[k] = ns_since(a); sink = sink + vec[0]; }
                        report("mincore, one page", t);
                }
                ::munmap(const_cast<unsigned char*>(m), std::size_t(st.st_size));
        }
        {
                auto const p = sample(2);
                std::vector<double> t(p.size());
                std::size_t ok = 0, part = 0;
                for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); ssize_t const r = nowait(p[k], buf); t[k] = ns_since(a); ok += r == 4096; part += r > 0 && r != 4096; sink = sink + unsigned(buf[0]); }
                char note[96]; std::snprintf(note, sizeof note, "(%zu full, %zu partial of %zu)", ok, part, p.size());
                report("NOWAIT read, hit", t, note);
                if (threads > 1) {
                        std::vector<std::vector<double>> tt(static_cast<std::size_t>(threads));
                        std::vector<std::thread> th;
                        for (int w = 0; w < threads; ++w) th.emplace_back([&, w] {
                                auto const q = sample(unsigned(100 + w)); char b[4096]; auto& v = tt[std::size_t(w)]; v.resize(q.size());
                                for (std::size_t k = 0; k < q.size(); ++k) { auto const a = Clock::now(); (void)nowait(q[k], b); v[k] = ns_since(a); }
                        });
                        for (auto& x : th) x.join();
                        std::vector<double> all; for (auto& v : tt) all.insert(all.end(), v.begin(), v.end());
                        report("NOWAIT read, hit, all threads at once", all);
                }
        }
        // ---- nothing in the page cache
        evict();
        {
                auto const p = sample(3);
                std::vector<double> t(p.size());
                std::size_t again = 0, got = 0, other = 0;
                for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); ssize_t const r = nowait(p[k], buf); int const e = errno; t[k] = ns_since(a); if (r == 4096) ++got; else if (r < 0 && e == EAGAIN) ++again; else ++other; }
                char note[128]; std::snprintf(note, sizeof note, "(%zu EAGAIN, %zu returned data, %zu other)", again, got, other);
                report("NOWAIT read, miss", t, note);
        }
        for (int how = 0; how < 3; ++how) {
                evict();
                unsigned char const* m = map(true);
                auto const p = sample(unsigned(10 + how));
                std::size_t const n = std::min<std::size_t>(p.size(), 3000);
                std::vector<double> call(n), until(n);
                std::size_t never = 0;
                for (std::size_t k = 0; k < n; ++k) {
                        auto const a = Clock::now();
                        if (how == 0) ::posix_fadvise(fd, off_t(p[k]) * 4096, 4096, POSIX_FADV_WILLNEED);
                        else if (how == 1) ::madvise(const_cast<unsigned char*>(m) + p[k] * 4096, 4096, MADV_WILLNEED);
                        else ::readahead(fd, off_t(p[k]) * 4096, 4096);
                        call[k] = ns_since(a);
                        bool in = false;
                        while (ns_since(a) < 50e6) { if (nowait(p[k], buf) == 4096) { in = true; break; } }
                        until[k] = ns_since(a); never += !in;
                }
                char const* name[3] = { "posix_fadvise(WILLNEED)", "madvise(MADV_WILLNEED)", "readahead()" };
                char what[96], note[64];
                std::snprintf(what, sizeof what, "request: %s, the call", name[how]); report(what, call);
                std::snprintf(what, sizeof what, "request: %s, until readable", name[how]); std::snprintf(note, sizeof note, "(%zu not within 50 ms)", never); report(what, until, note);
                ::munmap(const_cast<unsigned char*>(m), std::size_t(st.st_size));
        }
        {
                evict();
                auto const p = sample(20);
                std::size_t const n = std::min<std::size_t>(p.size(), 3000);
                std::vector<double> t(n);
                for (std::size_t k = 0; k < n; ++k) { auto const a = Clock::now(); if (::pread(fd, buf, 4096, off_t(p[k]) * 4096) < 0) ++sink; t[k] = ns_since(a); }
                report("blocking read of an absent page", t);
        }
        for (bool random : { true, false }) {
                evict();
                unsigned char const* m = map(random);
                auto const p = sample(random ? 21 : 22);
                std::size_t const n = std::min<std::size_t>(p.size(), 3000);
                std::vector<double> t(n);
                long const f0 = majflt();
                for (std::size_t k = 0; k < n; ++k) { auto const a = Clock::now(); sink = sink + m[p[k] * 4096]; t[k] = ns_since(a); }
                char note[96]; std::snprintf(note, sizeof note, "(%ld major faults)", majflt() - f0);
                report(random ? "mapped, absent page, MADV_RANDOM" : "mapped, absent page, default read-ahead", t, note);
                ::munmap(const_cast<unsigned char*>(m), std::size_t(st.st_size));
        }
        return 0;
}
