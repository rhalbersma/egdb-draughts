//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// An adversarial test of the protocol by which a helper thread reuses the slots of a direct-mapped cache of blocks
// while search threads read them without locks.
//
//   tags[slot]    atomic u32: block number + 1, or 0 (nothing readable here). Written by the helper only.
//   epoch         atomic u64. Written by the helper only.
//   seen[thread]  atomic u64 on a cache line of its own: the epoch the thread read when its batch began, 0: offline.
//
//   search thread   batch:    seen = epoch (acquire, release); per block: tag (acquire) == number + 1 ? read the slot
//                                                                        : push the number on its own request ring
//                   idle:     seen = 0 (release)
//                   waking:   seen = epoch (seq_cst), the first tag read after it seq_cst
//   helper          per batch of victims: tags = 0 (seq_cst); epoch = E + 1 (release); wait until every thread has
//                   seen == 0 or seen >= E + 1 (seq_cst loads); write the blocks; tags = number + 1 (release)
//
// The cache is tiny and the blocks many, so slots are reused all the time. A block's words are a function of its
// number and the word's place; the helper first fills a slot with rubbish, then with the block. A reader checks every
// word of every block it was allowed to read. Readers take batches of random length, go idle and wake, and now and
// then sleep in the middle of a batch.
//
//   epochtest seconds readers [mode]     mode: ok (default), nograce (the helper does not wait),
//                                              weakwake (waking uses release and acquire)
// Build also with -fsanitize=thread: in mode ok it must report nothing.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr std::size_t SLOTS = 64, BLOCKS = 4096, WORDS = 512, RING = 1024, BATCH = 16;

std::uint64_t word_of(std::uint32_t block, std::size_t i) { std::uint64_t x = (std::uint64_t(block) << 20) ^ i; x *= 0x9E3779B97F4A7C15ULL; return x ^ (x >> 29); }

struct alignas(64) Seen { std::atomic<std::uint64_t> v{ 0 }; };
struct alignas(64) Ring {                                       // one writer (a search thread), one reader (the helper)
        std::atomic<std::uint32_t> head{ 0 }, tail{ 0 };
        std::uint32_t item[RING];
        bool push(std::uint32_t x)
        {
                std::uint32_t const h = head.load(std::memory_order_relaxed);
                if (h - tail.load(std::memory_order_acquire) == RING) return false;
                item[h % RING] = x;
                head.store(h + 1, std::memory_order_release);
                return true;
        }
        bool pop(std::uint32_t& x)
        {
                std::uint32_t const t = tail.load(std::memory_order_relaxed);
                if (t == head.load(std::memory_order_acquire)) return false;
                x = item[t % RING];
                tail.store(t + 1, std::memory_order_release);
                return true;
        }
};

std::atomic<std::uint32_t> tags[SLOTS];
std::atomic<std::uint64_t> epoch{ 1 };
alignas(64) std::uint64_t arena[SLOTS][WORDS];
std::atomic<bool> stop{ false };
std::atomic<std::uint64_t> n_hits{ 0 }, n_misses{ 0 }, n_dropped{ 0 }, n_wrong{ 0 }, n_wakes{ 0 }, n_naps{ 0 };

void reader(int id, Seen& seen, Ring& ring, bool weakwake)
{
        std::mt19937_64 rng(1000 + std::uint64_t(id));
        std::uint64_t hits = 0, misses = 0, dropped = 0, wrong = 0, wakes = 0, naps = 0;
        bool offline = true;
        while (!stop.load(std::memory_order_relaxed)) {
                bool first_seq = false;
                if (offline) {
                        if (weakwake) seen.v.store(epoch.load(std::memory_order_acquire), std::memory_order_release);
                        else { seen.v.store(epoch.load(std::memory_order_seq_cst), std::memory_order_seq_cst); first_seq = true; }
                        offline = false; ++wakes;
                } else
                        seen.v.store(epoch.load(std::memory_order_acquire), std::memory_order_release);
                std::size_t const m = 1 + rng() % BATCH;
                std::uint32_t want[BATCH];
                bool have[BATCH];
                // step 1 for the whole batch: the tags
                for (std::size_t i = 0; i < m; ++i) {
                        want[i] = std::uint32_t(rng() % BLOCKS);
                        std::uint32_t const tag = tags[want[i] % SLOTS].load(first_seq ? std::memory_order_seq_cst : std::memory_order_acquire);
                        first_seq = false;
                        have[i] = tag == want[i] + 1;
                        if (!have[i]) { ++misses; dropped += !ring.push(want[i]); }
                }
                if (rng() % 4096 == 0) { ++naps; std::this_thread::sleep_for(std::chrono::microseconds(200 + rng() % 2000)); }      // held up within a batch
                // later steps: the blocks themselves
                for (std::size_t i = 0; i < m; ++i) {
                        if (!have[i]) continue;
                        std::uint64_t const* const p = arena[want[i] % SLOTS];
                        bool good = true;
                        for (std::size_t w = 0; w < WORDS; ++w) good &= p[w] == word_of(want[i], w);
                        ++hits; wrong += !good;
                }
                if (rng() % 256 == 0) {                                                 // idle for a while
                        seen.v.store(0, std::memory_order_release);
                        offline = true;
                        if (rng() % 4 == 0) std::this_thread::sleep_for(std::chrono::microseconds(rng() % 300)); else std::this_thread::yield();
                }
        }
        seen.v.store(0, std::memory_order_release);
        n_hits += hits; n_misses += misses; n_dropped += dropped; n_wrong += wrong; n_wakes += wakes; n_naps += naps;
}

void helper(std::vector<Seen>& seen, std::vector<Ring>& rings, bool nograce, std::uint64_t& admitted, std::uint64_t& batches, std::uint64_t& waits)
{
        std::vector<std::uint32_t> batch;
        std::vector<std::uint8_t> taken(SLOTS);
        while (!stop.load(std::memory_order_relaxed)) {
                batch.clear();
                std::fill(taken.begin(), taken.end(), 0);
                for (Ring& r : rings) {
                        std::uint32_t x;
                        for (int k = 0; k < 8 && r.pop(x); ++k) {
                                std::size_t const s = x % SLOTS;
                                if (taken[s] || tags[s].load(std::memory_order_relaxed) == x + 1) continue;   // a slot once per batch; already there
                                taken[s] = 1; batch.push_back(x);
                        }
                }
                if (batch.empty()) { std::this_thread::yield(); continue; }
                for (std::uint32_t x : batch) tags[x % SLOTS].store(0, std::memory_order_seq_cst);
                std::uint64_t const e = epoch.load(std::memory_order_relaxed) + 1;
                epoch.store(e, std::memory_order_release);
                if (!nograce)
                        for (Seen& s : seen)
                                for (;;) {
                                        std::uint64_t const v = s.v.load(std::memory_order_seq_cst);
                                        if (v == 0 || v >= e) break;
                                        ++waits; std::this_thread::yield();
                                }
                for (std::uint32_t x : batch) {
                        std::uint64_t* const p = arena[x % SLOTS];
                        for (std::size_t w = 0; w < WORDS; ++w) p[w] = ~std::uint64_t(0);        // rubbish first
                        for (std::size_t w = 0; w < WORDS; ++w) p[w] = word_of(x, w);
                        tags[x % SLOTS].store(x + 1, std::memory_order_release);
                }
                admitted += batch.size(); ++batches;
        }
}

}       // namespace

int main(int argc, char** argv)
{
        if (argc < 3) { std::fprintf(stderr, "usage: epochtest seconds readers [ok|nograce|weakwake]\n"); return 2; }
        double const seconds = std::atof(argv[1]);
        int const readers = std::atoi(argv[2]);
        std::string const mode = argc > 3 ? argv[3] : "ok";
        std::vector<Seen> seen(static_cast<std::size_t>(readers));
        std::vector<Ring> rings(static_cast<std::size_t>(readers));
        std::uint64_t admitted = 0, batches = 0, waits = 0;
        std::thread h(helper, std::ref(seen), std::ref(rings), mode == "nograce", std::ref(admitted), std::ref(batches), std::ref(waits));
        std::vector<std::thread> ts;
        for (int i = 0; i < readers; ++i) ts.emplace_back(reader, i, std::ref(seen[std::size_t(i)]), std::ref(rings[std::size_t(i)]), mode == "weakwake");
        std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
        stop = true;
        for (auto& t : ts) t.join();
        h.join();
        std::printf("%s: %d readers, %.0f s: %llu blocks read and checked, %llu WRONG; %llu misses (%llu requests dropped), %llu admissions in %llu batches, "
                    "%llu waits for a reader, %llu wake-ups, %llu naps within a batch\n", mode.c_str(), readers, seconds,
                    static_cast<unsigned long long>(n_hits.load()), static_cast<unsigned long long>(n_wrong.load()), static_cast<unsigned long long>(n_misses.load()),
                    static_cast<unsigned long long>(n_dropped.load()), static_cast<unsigned long long>(admitted), static_cast<unsigned long long>(batches),
                    static_cast<unsigned long long>(waits), static_cast<unsigned long long>(n_wakes.load()), static_cast<unsigned long long>(n_naps.load()));
        return n_wrong.load() != 0;
}
