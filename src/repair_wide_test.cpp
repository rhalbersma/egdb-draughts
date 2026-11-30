// Test of src/repair_vf.hpp: the 12-bit RePair through compress_wide_source, with the sequence on disk until it fits
// the given number of symbols, against compress_wide in memory: the files and final sequences must be identical.
//   g++ -O2 -std=gnu++23 -march=native -Isrc src/repair_wide_test.cpp -o repair_wide_test
//   ./repair_wide_test 50000000 0 0 x                  in memory
//   ./repair_wide_test 50000000 1 1000000 seq.tmp      on disk down to a million symbols
// the disk-then-memory 12-bit RePair against the in-memory one: the same grammar and sequence, byte for byte
#include "repair_vf.hpp"
#include <chrono>
#include <cstdio>
#include <random>
#include <sys/resource.h>
static long rss_mb() { rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_maxrss / 1024; }
int main(int argc, char** argv)
{
        std::uint64_t const n = argc > 1 ? std::stoull(argv[1]) : 50000000;
        int const mode = argc > 2 ? std::atoi(argv[2]) : 0;                 // 0: in memory, 1: source with the given limit
        std::uint64_t const ram = argc > 3 ? std::stoull(argv[3]) : 0;
        unsigned const T = 40;
        // runs of geometric length over T values, with noise: roughly what a filled table looks like
        auto gen = [&](rpvf::Feed16 const& feed) {
                std::mt19937_64 rng(7);
                std::geometric_distribution<int> run(0.01);
                std::vector<std::uint16_t> buf;
                buf.reserve(1 << 16);
                std::uint64_t done = 0;
                std::uint16_t v = 0;
                while (done < n) {
                        int const r = 1 + run(rng);
                        v = std::uint16_t(rng() % 7 == 0 ? rng() % T : (v + 1) % T);
                        for (int k = 0; k < r && done < n; ++k, ++done) {
                                buf.push_back(rng() % 50 == 0 ? std::uint16_t(rng() % T) : v);
                                if (buf.size() == buf.capacity()) { feed(buf.data(), buf.size()); buf.clear(); }
                        }
                }
                if (!buf.empty()) feed(buf.data(), buf.size());
        };
        std::array<std::uint16_t, 256> value{};
        for (unsigned t = 0; t < T; ++t) value[t] = std::uint16_t(t);
        std::vector<std::uint16_t> fin;
        auto const t0 = std::chrono::steady_clock::now();
        std::vector<std::uint8_t> out;
        rpvf::WideStats st;
        if (mode == 0) {
                std::vector<std::uint16_t> seq; seq.reserve(n);
                gen([&](std::uint16_t const* d, std::size_t k) { seq.insert(seq.end(), d, d + k); });
                out = rpvf::compress_wide(std::move(seq), n, T, value, 4096, 4, 4095, &fin);
        } else out = rpvf::compress_wide_source(gen, n, T, value, ram, std::string(argv[4]), 4096, 4, 4095, &fin, &st);
        double const sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::uint64_t h = 1469598103934665603ull;
        for (std::uint8_t b : out) h = (h ^ b) * 1099511628211ull;
        for (std::uint16_t x : fin) h = (h ^ x) * 1099511628211ull;
        std::printf("n %llu mode %d ram %llu: %zu bytes, final %zu symbols, hash %016llx, %d disk passes, %llu disk bytes, %llu symbols at switch, %.1f s, peak %ld MB\n",
                    (unsigned long long)n, mode, (unsigned long long)ram, out.size(), fin.size(), (unsigned long long)h, st.disk_passes,
                    (unsigned long long)st.disk_bytes, (unsigned long long)st.symbols_at_switch, sec, rss_mb());
        return 0;
}
