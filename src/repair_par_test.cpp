// Test of src/repair_vf.hpp: pair_wide (parallel, a byte per position) against compress_wide (one thread, 16 bits):
// the files and final sequences must be identical, for any number of threads.
//   g++ -O2 -std=gnu++23 -march=native -Isrc src/repair_par_test.cpp -o repair_par_test -ltbb
//   ./repair_par_test 50000000 40 1 2 4 10             n positions, T terminals, then the thread counts to try
#include "repair_vf.hpp"
#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <sys/resource.h>
static long rss_mb() { rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_maxrss / 1024; }
static double since(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
int main(int argc, char** argv)
{
        std::uint64_t const n = argc > 1 ? std::stoull(argv[1]) : 50000000;
        unsigned const T = argc > 2 ? unsigned(std::stoul(argv[2])) : 40;
        int const noise = std::getenv("NOISE") ? std::atoi(std::getenv("NOISE")) : 50;    // one symbol in noise is random
        // runs of geometric length over T values, with noise; long runs now and then (as the drawn stretches of a table)
        std::vector<std::uint8_t> data(n);
        {
                std::mt19937_64 rng(7);
                std::geometric_distribution<int> run(std::getenv("RUNP") ? std::atof(std::getenv("RUNP")) : 0.01);
                std::uint64_t done = 0;
                std::uint8_t v = 0;
                while (done < n) {
                        int const r = rng() % 100 == 0 ? 1 + int(rng() % 3000000) : 1 + run(rng);
                        v = std::uint8_t(rng() % 7 == 0 ? rng() % T : (v + 1) % T);
                        for (int k = 0; k < r && done < n; ++k, ++done) data[done] = rng() % unsigned(noise) == 0 ? std::uint8_t(rng() % T) : v;
                }
        }
        std::array<std::uint16_t, 256> value{};
        for (unsigned t = 0; t < T; ++t) value[t] = std::uint16_t(t);
        auto t0 = std::chrono::steady_clock::now();
        std::vector<std::uint16_t> ref_fin;
        std::vector<std::uint8_t> ref;
        {
                std::vector<std::uint16_t> seq(data.begin(), data.end());
                ref = rpvf::compress_wide(std::move(seq), n, T, value, 4096, 4, 4095, &ref_fin);
        }
        std::printf("reference: %zu bytes, %zu symbols, %.2f s\n", ref.size(), ref_fin.size(), since(t0));
        int bad = 0;
        for (int a = 3; a < argc; ++a) {
                int const th = std::atoi(argv[a]);
                rpvf::PairStats st;
                t0 = std::chrono::steady_clock::now();
                rpvf::WideGrammar g = rpvf::pair_wide([&](std::uint64_t lo, std::uint64_t hi, std::uint8_t* out) { std::memcpy(out, data.data() + lo, hi - lo); },
                                                      n, T, 4096, 4, 4095, th, &st);
                double const sec = since(t0);
                std::vector<std::uint8_t> const out = rpvf::write_wide(g.seq, n, T, value, g.left, g.right, g.length, g.uniform);
                bool const same = out == ref && g.seq == ref_fin;
                bad += !same;
                std::printf("threads %2d: %s, %d passes (%d in bytes), %llu symbols at widening (%s), %.2f s, peak %ld MB\n", th, same ? "identical" : "DIFFERENT",
                            st.passes, st.byte_passes, (unsigned long long)st.symbols_at_widen, st.widened_in_place ? "in place" : "new array", sec, rss_mb());
        }
        return bad ? 1 : 0;
}
