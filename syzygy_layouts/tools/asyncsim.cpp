//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// A timed replay of a sequence of block numbers against a direct-mapped cache that is filled by a helper, not by the
// thread that misses: a miss returns at once, the block arrives later.
//
//   asyncsim blocks.u64 [probes_per_s ...]          (the file: sl bench with SL_CACHESIM=1 SL_BLOCKSEQ=file)
//
// Probes arrive at a fixed rate in the file's order. A miss asks the helper for the block unless that block is already
// on its way. The helper starts requests at most RATE per second; a block is readable IO after its request started.
// The slot of a block is its number modulo the number of slots. Taking a slot for another block:
//   retire first   the old block stops being readable when the request starts; the new one is readable after
//                  max(IO, GRACE) + COPY
//   load first     the old block stays readable until the new one has been read (IO), then GRACE + COPY with neither
// A request is not taken (the probe has to ask again later) while the slot is still changing hands, or while the
// block in it became readable less than the minimum residence time ago.
//
// Every probe ends as one of:
//   hit          the block is readable
//   first        miss, the block was never asked for before
//   pending      miss, the block is on its way
//   retirement   miss, the block is the one leaving its slot (no longer readable, the slot not yet reused)
//   conflict     miss, the block was asked for before and another block has its slot
// Counted over the second half of the sequence.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr double IO = 30e3, GRACE = 5e3, COPY = 1e3;           // ns
constexpr double RATE = 160000;                                 // requests the helper starts per second

struct Slot {
        std::int64_t res = -1, old = -1;                        // the block that has the slot; the one it replaced
        double avail = 0, old_until = 0;                        // res readable from; old readable until
        std::uint32_t uses = 0, old_uses = 0;
};

void run(std::vector<std::uint32_t> const& seq, std::size_t blocks, std::size_t distinct, double pps, std::size_t frac, bool load_first, double residence)
{
        std::size_t const slots = distinct / frac;
        std::vector<Slot> S(slots);
        std::vector<std::uint8_t> seen(blocks, 0), missed_last(blocks, 0);
        std::vector<double> evicted(blocks, -1e18);
        double const dt = 1e9 / pps, gap_ns = load_first ? GRACE + COPY : std::max(IO, GRACE) + COPY;
        double helper_next = 0, queue_sum = 0, queue_max = 0;
        std::uint64_t hit = 0, first = 0, pending = 0, retirement = 0, conflict = 0, n = 0;
        std::uint64_t taken = 0, not_taken_busy = 0, not_taken_young = 0, admitted = 0, unused = 0, uses_sum = 0, back_1ms = 0, back_10ms = 0, again = 0, again_hit = 0;
        std::vector<std::uint32_t> use_hist;
        auto const retire = [&](std::uint32_t uses, bool counted) { if (counted) { ++admitted; unused += uses == 0; uses_sum += uses; use_hist.push_back(uses); } };
        for (std::size_t k = 0; k < seq.size(); ++k) {
                double const t = double(k) * dt;
                bool const c = k >= seq.size() / 2;
                std::uint32_t const x = seq[k];
                Slot& s = S[x % slots];
                bool ok = false;
                int kind = 0;                                   // 1 first, 2 pending, 3 retirement, 4 conflict
                if (s.res == x) { ok = t >= s.avail; if (ok) ++s.uses; else kind = 2; }
                else if (s.old == x && t < s.old_until) { ok = true; ++s.old_uses; }
                else kind = !seen[x] ? 1 : (s.old == x && t < s.avail) ? 3 : 4;
                if (c) {
                        ++n;
                        if (missed_last[x]) { ++again; again_hit += ok; }
                        (ok ? hit : kind == 1 ? first : kind == 2 ? pending : kind == 3 ? retirement : conflict) += 1;
                }
                missed_last[x] = !ok;
                seen[x] = 1;
                if (ok || kind == 2) continue;
                // ask the helper
                if (t < s.avail) { not_taken_busy += c; continue; }
                if (s.res >= 0 && t - s.avail < residence) { not_taken_young += c; continue; }
                double const start = std::max(t, helper_next);
                helper_next = start + 1e9 / RATE;
                if (c) { ++taken; queue_sum += start - t; queue_max = std::max(queue_max, start - t); back_1ms += t - evicted[x] < 1e6; back_10ms += t - evicted[x] < 1e7; }
                if (s.old >= 0) retire(s.old_uses, c);
                s.old = s.res; s.old_uses = s.uses;
                s.old_until = load_first ? start + IO : start;
                if (s.old >= 0) evicted[std::size_t(s.old)] = s.old_until;
                s.res = x; s.uses = 0;
                s.avail = load_first ? start + IO + GRACE + COPY : start + std::max(IO, GRACE) + COPY;
        }
        std::sort(use_hist.begin(), use_hist.end());
        double const secs = double(seq.size() - seq.size() / 2) * dt / 1e9, dn = double(n);
        // the share of slot time with neither block readable
        double const gap_share = double(taken) * gap_ns / (double(slots) * secs * 1e9);
        std::printf("%.0f,1/%zu,%zu,%s,%.0f,%.4f,%.4f,%.4f,%.4f,%.4f,%.0f,%.4f,%.4f,%.4f,%.2f,%u,%.4f,%.4f,%.4f,%.6f,%.1f,%.1f\n", pps, frac, slots, load_first ? "load-first" : "retire-first", residence / 1e3,
                    double(hit) / dn, double(first) / dn, double(pending) / dn, double(retirement) / dn, double(conflict) / dn,
                    double(taken) / secs, double(not_taken_busy) / dn, double(not_taken_young) / dn,
                    admitted ? double(unused) / double(admitted) : 0.0, admitted ? double(uses_sum) / double(admitted) : 0.0, use_hist.empty() ? 0u : use_hist[use_hist.size() / 2],
                    taken ? double(back_1ms) / double(taken) : 0.0, taken ? double(back_10ms) / double(taken) : 0.0, again ? double(again_hit) / double(again) : 0.0,
                    gap_share, taken ? queue_sum / double(taken) / 1e3 : 0.0, queue_max / 1e3);
}

}       // namespace

int main(int argc, char** argv)
{
        if (argc < 2) { std::fprintf(stderr, "usage: asyncsim blocks.u64 [probes_per_s ...]\n"); return 2; }
        std::FILE* const f = std::fopen(argv[1], "rb");
        if (!f) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
        std::vector<std::uint32_t> seq;
        std::uint64_t v;
        while (std::fread(&v, 8, 1, f) == 1) seq.push_back(std::uint32_t(v));
        std::fclose(f);
        std::vector<std::uint32_t> d = seq;
        std::sort(d.begin(), d.end());
        std::size_t const blocks = std::size_t(d.back()) + 1;
        std::size_t const distinct = std::size_t(std::unique(d.begin(), d.end()) - d.begin());
        std::vector<double> rates;
        for (int i = 2; i < argc; ++i) rates.push_back(std::atof(argv[i]));
        if (rates.empty()) rates = { 1e6 };
        std::printf("# %zu probes, %zu distinct blocks; io %.0f us, grace %.0f us, copy %.0f us, the helper starts at most %.0f requests per second\n", seq.size(), distinct, IO / 1e3, GRACE / 1e3, COPY / 1e3, RATE);
        std::printf("# probes_per_s,cache_share,slots,order,min_residence_us,hit,first,pending,retirement,conflict,requests_per_s,not_taken_slot_changing,not_taken_block_young,"
                    "admitted_never_used,uses_per_admission_mean,uses_per_admission_median,requested_within_1ms_of_leaving,within_10ms,next_probe_after_a_miss_hits,slot_time_unreadable,queue_mean_us,queue_max_us\n");
        for (double pps : rates)
                for (std::size_t frac : { 2, 4, 16 })
                        for (bool lf : { false, true })
                                for (double r : { 0.0, 30e3, 100e3, 300e3, 1000e3 }) run(seq, blocks, distinct, pps, frac, lf, r);
        return 0;
}
