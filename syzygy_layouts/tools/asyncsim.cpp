//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// A timed replay of a sequence of block numbers against a direct-mapped cache that is filled by a helper, not by the
// thread that misses: a miss returns at once, the block arrives later.
//
//   asyncsim blocks.u64 [probes_per_s ...]          (the file: sl bench with SL_CACHESIM=1 SL_BLOCKSEQ=file)
//
// Probes arrive at a fixed rate in the file's order. A miss asks for the block unless it is already queued or on its
// way. Asking:
//   once       the first miss of a block puts it in the helper's queue
//   twice      the second miss does (misses are counted since the block was last queued)
//   adaptive   once while fewer than 16 requests wait, else twice
// The queue holds QUEUE requests; when it is full either the new request is dropped or the oldest one. The helper
// starts at most RATE requests per second, oldest first. A request whose slot is still changing hands is dropped.
// Otherwise the block that has the slot (the block's number modulo the number of slots) stops being readable at once
// and the new one is readable max(IO, GRACE) + COPY later.
//
// Every probe ends as one of: hit; first (miss, never probed before); pending (miss, queued or on its way);
// conflict (any other miss). Counted over the second half of the sequence.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>

namespace {

constexpr double IO = 30e3, GRACE = 5e3, COPY = 1e3;           // ns
constexpr double RATE = 160000;                                 // requests the helper starts per second

struct Slot { std::int64_t res = -1; double avail = 0; std::uint32_t uses = 0; };
struct Request { std::uint32_t block; double asked; };

// mode: 1 once, 2 twice, 0 adaptive
void run(std::vector<std::uint32_t> const& seq, std::size_t blocks, std::size_t distinct, double pps, std::size_t frac, int mode, std::size_t queue_size, bool drop_oldest)
{
        std::size_t const slots = distinct / frac;
        std::vector<Slot> S(slots);
        std::vector<std::uint8_t> seen(blocks, 0), missed_last(blocks, 0), queued(blocks, 0), asks(blocks, 0);
        std::vector<std::uint32_t> missed(blocks, 0);          // missed probes of the block since it last left the cache
        std::deque<Request> Q;
        double const dt = 1e9 / pps;
        double helper_next = 0;
        std::uint64_t hit = 0, first = 0, pending = 0, conflict = 0, n = 0, filtered = 0, dropped = 0, slot_busy = 0, started = 0, admitted = 0, unused = 0, uses_sum = 0, again = 0, again_hit = 0;
        std::uint64_t pre[2][3] = {};                           // [used after admission][missed probes before it: 1, 2, more]
        std::vector<float> ages;
        for (std::size_t k = 0; k < seq.size(); ++k) {
                double const t = double(k) * dt;
                bool const c = k >= seq.size() / 2;
                // the helper, up to now
                while (!Q.empty() && std::max(helper_next, Q.front().asked) <= t) {
                        Request const r = Q.front(); Q.pop_front();
                        double const start = std::max(helper_next, r.asked);
                        Slot& s = S[r.block % slots];
                        queued[r.block] = 0;
                        if (start < s.avail) { slot_busy += c; continue; }
                        helper_next = start + 1e9 / RATE;
                        if (s.res >= 0) {
                                std::uint32_t const m = missed[std::size_t(s.res)];
                                if (c) { ++admitted; unused += s.uses == 0; uses_sum += s.uses; ++pre[s.uses > 0][m <= 1 ? 0 : m == 2 ? 1 : 2]; }
                                missed[std::size_t(s.res)] = 0;
                        }
                        s.res = r.block; s.uses = 0; s.avail = start + std::max(IO, GRACE) + COPY;
                        if (c) { ++started; ages.push_back(float(s.avail - r.asked)); }
                }
                std::uint32_t const x = seq[k];
                Slot& s = S[x % slots];
                bool ok = false, wait = false;
                if (s.res == x) { ok = t >= s.avail; wait = !ok; if (ok) ++s.uses; }
                else wait = queued[x];
                if (c) {
                        ++n;
                        if (missed_last[x]) { ++again; again_hit += ok; }
                        (ok ? hit : wait ? pending : !seen[x] ? first : conflict) += 1;
                }
                missed_last[x] = !ok;
                seen[x] = 1;
                if (ok) continue;
                ++missed[x];
                if (wait) continue;
                if (asks[x] < 255) ++asks[x];
                if (asks[x] < (mode ? mode : Q.size() >= 16 ? 2 : 1)) { filtered += c; continue; }
                if (Q.size() == queue_size) {
                        dropped += c;
                        if (!drop_oldest) continue;
                        queued[Q.front().block] = 0; Q.pop_front();
                }
                Q.push_back({ x, t }); queued[x] = 1; asks[x] = 0;
        }
        std::sort(ages.begin(), ages.end());
        double const secs = double(seq.size() - seq.size() / 2) * dt / 1e9, dn = double(n);
        auto const share = [&](int u, int i) { double const tot = double(pre[u][0] + pre[u][1] + pre[u][2]); return tot > 0 ? double(pre[u][i]) / tot : 0.0; };
        std::printf("%.0f,1/%zu,%s,%zu,%s,%.4f,%.4f,%.4f,%.4f,%.0f,%.0f,%.0f,%.0f,%.4f,%.2f,%.4f,%.1f,%.1f,%.1f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", pps, frac, mode == 1 ? "once" : mode == 2 ? "twice" : "adaptive", queue_size, drop_oldest ? "oldest" : "new",
                    double(hit) / dn, double(first) / dn, double(pending) / dn, double(conflict) / dn,
                    double(started) / secs, double(filtered) / secs, double(dropped) / secs, double(slot_busy) / secs,
                    admitted ? double(unused) / double(admitted) : 0.0, admitted ? double(uses_sum) / double(admitted) : 0.0, again ? double(again_hit) / double(again) : 0.0,
                    ages.empty() ? 0.0 : double(ages[ages.size() / 2]) / 1e3, ages.empty() ? 0.0 : double(ages[ages.size() * 9 / 10]) / 1e3, ages.empty() ? 0.0 : double(ages[ages.size() * 99 / 100]) / 1e3,
                    share(0, 0), share(0, 1), share(0, 2), share(1, 0), share(1, 1), share(1, 2));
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
        std::printf("# probes_per_s,cache_share,asking,queue,dropped_when_full,hit,first,pending,conflict,reads_per_s,asks_filtered_per_s,dropped_per_s,slot_changing_per_s,"
                    "admitted_never_used,uses_per_admission,next_probe_after_a_miss_hits,ask_to_readable_us_p50,p90,p99,"
                    "never_used:missed_before_1,2,more,used:missed_before_1,2,more\n");
        for (double pps : rates)
                for (std::size_t frac : { 2, 4, 16 })
                        for (std::size_t q : { 64, 1024 })
                                for (bool oldest : { false, true })
                                        for (int mode : { 1, 2, 0 }) run(seq, blocks, distinct, pps, frac, mode, q, oldest);
        return 0;
}
