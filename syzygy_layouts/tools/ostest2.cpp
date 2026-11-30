//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// Follow-ups to ostest, on one file, per 4 KiB page. Linux.
// usage: ostest2 miss <file>        a read that cannot wait, on absent pages: after emptying all caches (the filesystem's
//                                   block maps too), after evicting the file's data only, and a second time on the same
//                                   pages
//        ostest2 pressure <file>    run inside a memory-limited group smaller than the file: what a mapped access costs,
//                                   how often a page touched d accesses ago is still resident, and the cost of the read
//                                   that cannot wait and of a page request there
//        ostest2 submit <file>      how fast one thread can request absent pages: one call per page, and one call per
//                                   run of adjacent pages
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;
static double ns_since(Clock::time_point a) { return std::chrono::duration<double, std::nano>(Clock::now() - a).count(); }
static void report(char const* what, std::vector<double> v, char const* note = "")
{
        if (v.empty()) { std::printf("%-52s no samples %s\n", what, note); return; }
        std::sort(v.begin(), v.end());
        auto const q = [&](double p) { return v[std::min(v.size() - 1, std::size_t(p * double(v.size())))] / 1000.0; };
        std::printf("%-52s n %6zu  p50 %8.2f  p95 %8.2f  p99 %8.2f  p99.9 %8.2f  max %9.2f us  %s\n", what, v.size(), q(0.5), q(0.95), q(0.99), q(0.999), v.back() / 1000.0, note);
}
static void drop_caches() { ::sync(); if (FILE* f = std::fopen("/proc/sys/vm/drop_caches", "w")) { std::fputs("3\n", f); std::fclose(f); } }
static long majflt() { rusage r; ::getrusage(RUSAGE_THREAD, &r); return r.ru_majflt; }

int main(int argc, char** argv)
{
        if (argc < 3) { std::fprintf(stderr, "usage: ostest2 miss|pressure|submit <file>\n"); return 2; }
        std::string const mode = argv[1];
        int const fd = ::open(argv[2], O_RDONLY);
        if (fd < 0) { std::perror("open"); return 1; }
        struct stat st; ::fstat(fd, &st);
        std::size_t const pages = std::size_t(st.st_size) / 4096;
        char buf[4096];
        volatile unsigned sink = 0;
        auto const nowait = [&](std::size_t page) { iovec v{ buf, 4096 }; return ::preadv2(fd, &v, 1, off_t(page) * 4096, RWF_NOWAIT); };
        auto const read_all = [&] { std::vector<char> b(1 << 20); for (off_t o = 0; ::pread(fd, b.data(), b.size(), o) > 0; o += off_t(b.size())) {} };
        auto const sample = [&](unsigned seed, std::size_t want) {
                std::mt19937_64 rng(seed);
                std::vector<std::size_t> p(want);
                for (auto& x : p) x = rng() % pages;
                std::sort(p.begin(), p.end()); p.erase(std::unique(p.begin(), p.end()), p.end());
                std::shuffle(p.begin(), p.end(), rng);
                return p;
        };
        auto const time_miss = [&](char const* what, std::vector<std::size_t> const& p) {
                std::vector<double> t(p.size());
                std::size_t again = 0, got = 0;
                for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); ssize_t const r = nowait(p[k]); int const e = errno; t[k] = ns_since(a); got += r == 4096; again += r < 0 && e == EAGAIN; }
                char note[96]; std::snprintf(note, sizeof note, "(%zu refused, %zu returned data)", again, got);
                report(what, t, note);
        };
        std::printf("file of %zu pages of 4 KiB\n", pages);
        if (mode == "miss") {
                auto const p = sample(3, 20000);
                ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); drop_caches();
                time_miss("refused read: all caches emptied", p);
                time_miss("refused read: same pages again", p);
                read_all();                                     // data and block maps in memory
                ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); // the data out, the maps stay
                time_miss("refused read: data evicted, block maps warm", sample(4, 20000));
                time_miss("refused read: same again", sample(4, 20000));
        } else if (mode == "submit") {
                for (int clustered = 0; clustered < 2; ++clustered) {
                        read_all(); ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
                        std::vector<std::size_t> p;
                        if (!clustered) p = sample(5, 20000);
                        else { for (std::size_t s : sample(6, 2000)) for (std::size_t j = 0; j < 16 && s + j < pages; ++j) p.push_back(s + j); }
                        for (int coalesce = 0; coalesce < 2; ++coalesce) {
                                if (coalesce && !clustered) continue;
                                read_all(); ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
                                std::vector<std::size_t> q = p;
                                if (coalesce) std::sort(q.begin(), q.end());
                                auto const a = Clock::now();
                                std::size_t calls = 0;
                                for (std::size_t k = 0; k < q.size();) {
                                        std::size_t n = 1;
                                        if (coalesce) while (k + n < q.size() && q[k + n] == q[k] + n) ++n;
                                        ::posix_fadvise(fd, off_t(q[k]) * 4096, off_t(n) * 4096, POSIX_FADV_WILLNEED);
                                        k += n; ++calls;
                                }
                                double const submit = ns_since(a);
                                std::size_t left = q.size();
                                while (left != 0 && ns_since(a) < 20e9) { left = 0; for (std::size_t x : q) left += nowait(x) != 4096; }
                                double const all = ns_since(a);
                                std::printf("request %zu absent pages, %s, %s: %zu calls in %.1f ms = %.0f pages/s requested (%.1f us per call); all readable after %.1f ms = %.0f pages/s (%.1f MiB/s)\n",
                                            q.size(), clustered ? "runs of 16" : "scattered", coalesce ? "one call per run" : "one call per page", calls, submit / 1e6, double(q.size()) / (submit / 1e9),
                                            submit / 1e3 / double(calls), all / 1e6, double(q.size()) / (all / 1e9), double(q.size()) * 4096 / 1048576 / (all / 1e9));
                        }
                }
        } else if (mode == "pressure") {
                unsigned char const* m = static_cast<unsigned char const*>(::mmap(nullptr, std::size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0));
                ::madvise(const_cast<unsigned char*>(m), std::size_t(st.st_size), MADV_RANDOM);
                auto const resident = [&](std::size_t page) { unsigned char v = 0; ::mincore(const_cast<unsigned char*>(m) + page * 4096, 4096, &v); return (v & 1) != 0; };
                // 1. uniform accesses through the mapping
                {
                        auto const p = sample(7, 20000);
                        std::vector<double> t(p.size());
                        long const f0 = majflt();
                        for (std::size_t k = 0; k < p.size(); ++k) { auto const a = Clock::now(); sink = sink + m[p[k] * 4096]; t[k] = ns_since(a); }
                        char note[64]; std::snprintf(note, sizeof note, "(%ld major faults)", majflt() - f0);
                        report("mapped access, uniform over the file", t, note);
                }
                // 2. is a page touched d accesses ago still resident? Half the accesses go to a new random page, half
                //    return to the page of d accesses ago, d spread evenly on a logarithmic scale
                {
                        std::mt19937_64 rng(8);
                        std::size_t const steps = 400000;
                        std::vector<std::size_t> hist(steps);
                        constexpr int B = 20;
                        std::size_t seen[B] = {}, still[B] = {};
                        std::uniform_real_distribution<double> u(0.0, 1.0);
                        for (std::size_t t = 0; t < steps; ++t) {
                                std::size_t page = rng() % pages;
                                if (t > 16 && (rng() & 1)) {
                                        std::size_t const d = std::max<std::size_t>(1, std::min<std::size_t>(t, std::size_t(std::exp2(u(rng) * 18.0))));
                                        page = hist[t - d];
                                        int const b = std::min(B - 1, int(std::log2(double(d))));
                                        ++seen[b]; still[b] += resident(page);
                                }
                                sink = sink + m[page * 4096];
                                hist[t] = page;
                        }
                        std::printf("still resident when returned to after d accesses (half of all accesses are to new pages):\n");
                        for (int b = 0; b < B; ++b) if (seen[b]) std::printf("   d %7d to %7d: %6.2f %% of %zu\n", 1 << b, (2 << b) - 1, 100.0 * double(still[b]) / double(seen[b]), seen[b]);
                }
                // 3. the read that cannot wait, and a page request, here
                {
                        std::vector<double> hit, miss;
                        std::mt19937_64 rng(9);
                        for (int k = 0; k < 40000; ++k) {
                                std::size_t const page = rng() % pages;
                                auto const a = Clock::now(); ssize_t const r = nowait(page); double const dt = ns_since(a);
                                (r == 4096 ? hit : miss).push_back(dt);
                                if (r != 4096 && (k & 3) == 0) sink = sink + m[page * 4096];     // bring some in, so that there are hits
                        }
                        report("read that cannot wait: hit", hit);
                        report("read that cannot wait: refused", miss);
                        std::vector<double> call, until; std::size_t never = 0;
                        for (int k = 0; k < 3000; ++k) {
                                std::size_t const page = rng() % pages;
                                if (nowait(page) == 4096) continue;
                                auto const a = Clock::now();
                                ::posix_fadvise(fd, off_t(page) * 4096, 4096, POSIX_FADV_WILLNEED);
                                call.push_back(ns_since(a));
                                bool in = false;
                                while (ns_since(a) < 50e6) if (nowait(page) == 4096) { in = true; break; }
                                until.push_back(ns_since(a)); never += !in;
                        }
                        char note[64]; std::snprintf(note, sizeof note, "(%zu not within 50 ms)", never);
                        report("page request: the call", call);
                        report("page request: until readable", until, note);
                }
        }
        return 0;
}
