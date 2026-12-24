//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// tbgen: two-sided builds of draughts databases, by the method of the Syzygy tablebases for chess: the passes follow
// those of Ronald de Man's generator rtbgen, and share its vocabulary; none of its code is used. Three metrics, with
// the per-material index of thompson86 (src/materials_6x6.hpp). Built once per rules (international draughts, or
// English checkers with -DEGDB_6X6_CHECKERS=1), objective (-DEGDB_OBJECTIVE, below) and board (see src/egdb_6x6.cpp:
// EGDB_WIDTH, EGDB_HEIGHT), and named as GCC names its cross compilers: <rules>[-<objective>]-<board>-tbgen (CMake:
// international-6x6-tbgen, checkers-giveaway-6x6-tbgen, international-10x10-tbgen, ...); `tbgen board` prints the
// board, the rules and the objective. Below, `tbgen` stands for any of them. The value of a position, for the side to
// move:
//   0          draw
//   2n + 2     win in n plies (n >= 1; giveaway n >= 0, 0: no move)
//   2n + 1     loss in n plies (n >= 0; 0: no move)
// 16 bits during the build; one byte per position and side in memory (the depth index, see to_depth; escape tokens
// beyond, see g_esc). The metric decides which moves end the count (as in thompson86):
//   dtm   none: the count runs to the end of the game
//   dtc   captures and promotions (a conversion into another material)
//   dtz   captures and man moves (the zeroing moves of the 25-move rule)
// After a goal move only the outcome of the position it leads to counts (win in 1 ply, or loss in 1 ply).
//
// Materials. Two-sided: both sides to move, wins and losses, so only one of each pair of a material and its colour
// mirror is built (the same 82 materials up to 6 pieces as strongly_solving_6x6/materials); a position in the other
// one is looked up as its mirror image. A build keeps the material in memory and writes its two probe files at the end
// (layout A, see "the probe files" below): <dir>/dtm/<name>.dtm, the depth index of every position whose side to move
// has no capture, and <dir>/wdl/<name>.wdl, its outcome. Nothing else is written. The materials a move leads into are
// read from their .dtm files (pass 0 and the exits; a capture position there is the best of its captures). Only dtm
// is built for now: dtc and dtz (whose exits need only the outcome, from the .wdl files) have no probe files yet.
//
// Groups. Captures and promotions (and in dtz man moves, which end the count) are looked up forward in pass 0, in
// finished files: no uncaptures. A dtm or dtc material is one group, with king moves and man moves inside; a dtz
// material is solved one distance at a time (man moves lead to a smaller distance), with king moves inside.
//
// Passes, in the manner of rtbgen: one byte array per group, both sides to move.
//   pass 0      every position looks up its moves out of the group: without a move inside it is decided at once
//               (captures are compulsory); otherwise its fastest win and its slowest loss through an exit are kept
//               (no loss if an exit draws or wins)
//   round n     losses in n: every position won in n - 1 unmoves to its predecessors, and each undecided one whose
//               exits lose by n is checked forward (rtbgen's check_loss): lost iff every move inside leads to a win
//               in fewer than n plies (pass 0 decides positions of any depth: they are a frontier at their level);
//               also every undecided position whose exits lose in n. Then wins in n: every position lost in n - 1
//               unmoves to its undecided predecessors, and every undecided position whose exit wins in n
// Two ways to find the positions of the previous ply, with the same files:
//   frontier    (default) bit planes of the wins and losses found in the previous round, and lists by level of the
//               positions decided in pass 0 and of the exit seeds: a round visits only these; the unmoves mark loss candidates in
//               a bit plane, and each candidate is checked once (rtbgen's delayed check; EGDB_FRONTIER_INLINE: at every
//               unmove)
//   cell8       one byte per position, the statuses inside, scans, reductions (solve_group_cell8)
//   scan        as rtbgen: every round scans the whole byte array for the values of the previous ply
// Within a round the losses read only wins of earlier rounds, and the wins only losses of earlier rounds, so each
// half can run in parallel (std::for_each, seq or par, over blocks of positions; every writer writes the same value).
// Rule 6: the group's arrays are in RAM; finished materials are read through read-only memory maps of their probe
// files; each probe file is written once, sequentially.
//
// build: g++-14 -std=c++23 -O2 -march=native -fopenmp -I<xstd-bits>/include -I<xstd-ints>/include
//        -I<xstd-misc>/include -I<tabula>/include tbgen/tbgen.cpp -lzstd -ltbb -o international-6x6-tbgen
// usage: tbgen build <dir> wp bp wm bm dtm [seq|par|threads=N] [bits=8|4] [primary=depth|wdl] [frontier|scan|cell8|rtb] [auto|groups|bytes|array] [stats] [material|tempi|configuration] [mem=MB]
//                                                            gen of one material (the probe files of the materials its
//                                                            moves lead into must exist): its .dtm and .wdl files; the
//                                                            sink by the claim mem=MB (auto: the bytes if rung 0 fits,
//                                                            else group files), or as given; the granularity of the
//                                                            groups (default material; below it man moves are exits)
//        tbver <dir> wp bp wm bm [seq|par|threads=N]        (the program tbver, -DEGDB_TBVER=1) ver of one material's
//                                                            probe files: every position against its moves, the .wdl
//                                                            against the .dtm
//        tbprobe <dir> [FEN...|-]                           (the program tbprobe, -DEGDB_TBPROBE=1) the value of each
//                                                            position and of each of its moves, from a store's probe
//                                                            files (as tbgen probe; -: the FENs on stdin)
//        tbgen board                                        the board and rules of this binary (e.g. "8x8 checkers")
//        tbgen configure n <metric> [granularity]           per stored material with at most n pieces: slots,
//                                                            positions, groups, the largest group, MB needed (rung 0);
//                                                            run once by a database project's configure step (plan:
//                                                            the same, its old name)
//        tbgen check <dir> <name>                           the integrity of a material's probe files (name as the
//                                                            store's, np-wp-bp-wm-bm): the tag, the XXH64 at the end and
//                                                            the package's structure. Exit 0 ok, 1 damaged, 77 not built
//                                                            (ctest's SKIP_RETURN_CODE)
//        tbgen checkall <dir> n dtm [threads]               every material of at most n pieces against egdb_6x6
//                                                            (built in memory); every value against its successors;
//                                                            the .wdl against the values
//        tbgen cmp86 <dir> <dir_thompson86> n dtm           the same half results (dmW, dmL) as thompson86, for every
//                                                            material of at most n pieces, both colours
//        tbgen probe <dir> [FEN...]                         the value of each position (default: the start position)
//                                                            and of each of its moves, from the probe files
// <dir>: the store, <data>/<rules>/<board> (see probe_path)

#define main egdb_6x6_main
#include "../src/egdb_6x6.cpp"
#undef main

#include "../src/materials_6x6.hpp"

#include "../src/positional_file.hpp"

#ifdef _WIN32
#include <io.h>
inline bool stdout_is_terminal() { return ::_isatty(::_fileno(stdout)) != 0; }
#else
#include <unistd.h>
inline bool stdout_is_terminal() { return ::isatty(STDOUT_FILENO) != 0; }
#endif
#include <atomic>
#include <cstdio>
#include <ctime>
#include <execution>
#include <filesystem>
#include <cassert>
#include <fstream>
#include <functional>
#include <random>
#include "../src/repair_vf.hpp"
#include "../syzygy_layouts/tables.hpp"
#include "../syzygy_layouts/package.hpp"
#include <boost/hash2/xxhash.hpp>
#include <optional>
#include <set>
#include <oneapi/tbb/global_control.h>
#if __has_include(<flat_set>)
#include <flat_set>
template<class T> using FlatSet = std::flat_set<T>;
#define EGDB_SORTED_UNIQUE std::sorted_unique
#else
#include <boost/container/flat_set.hpp>
template<class T> using FlatSet = boost::container::flat_set<T>;
#define EGDB_SORTED_UNIQUE boost::container::ordered_unique_range
#endif
#include <thread>
#include <tuple>

namespace {

// ---------------------------------------------------------------- the logs: numbers that read at a glance

// a number with thousands separators: 63836439921 -> 63,836,439,921
inline std::string thousands(std::uint64_t n)
{
        std::string const d = std::to_string(n);
        std::string o;
        for (std::size_t i = 0; i < d.size(); ++i) {
                if (i != 0 && (d.size() - i) % 3 == 0) o += ',';
                o += d[i];
        }
        return o;
}

// a duration: 0.2 s, 96.2 s, 2 min 13 s, 1 h 05 min 13 s
std::string duration(double s)
{
        if (s < 59.95) return std::format("{:.1f} s", s);              // below what rounds to 60.0
        auto const t = std::uint64_t(s + 0.5);
        if (t < 3600) return std::format("{} min {:02} s", t / 60, t % 60);
        return std::format("{} h {:02} min {:02} s", t / 3600, t / 60 % 60, t % 60);
}

// ---------------------------------------------------------------- the objective
//
// The same moves, another end of the game: a compile-time choice (-DEGDB_OBJECTIVE=0, 1 or 2; the targets
// international-6x6-tbgen, international-giveaway-6x6-tbgen, international-breakthrough-6x6-tbgen, and as for checkers):
//   0 standard     a side without moves (no pieces included) loses
//   1 giveaway     a side without moves (no pieces included) wins: a win in 0 plies. The dtm parity turns over: a win
//                  takes an even number of plies and a loss an odd one (WIN_PARITY)
//   2 breakthrough the first side to promote a man wins at once; a side without moves loses. A king never stands on the
//                  board, so only the materials of men exist, and a promotion is an exit that wins in 1
enum class Objective { standard, giveaway, breakthrough };
#ifndef EGDB_OBJECTIVE
#define EGDB_OBJECTIVE 0
#endif
constexpr Objective OBJECTIVE = Objective(EGDB_OBJECTIVE);
static_assert(OBJECTIVE == Objective::standard || OBJECTIVE == Objective::giveaway || OBJECTIVE == Objective::breakthrough, "EGDB_OBJECTIVE: 0, 1 or 2");
constexpr bool BREAKTHROUGH = OBJECTIVE == Objective::breakthrough, GIVEAWAY = OBJECTIVE == Objective::giveaway;
constexpr int WIN_PARITY = GIVEAWAY ? 0 : 1;                    // the plies of a dtm win, mod 2 (a loss: the other parity)
char const* objective_name() { return BREAKTHROUGH ? "breakthrough" : GIVEAWAY ? "giveaway" : "standard"; }
bool in_objective(Material m) { return !BREAKTHROUGH || (m.wk == 0 && m.bk == 0); }   // the materials the objective has

// ---------------------------------------------------------------- values

constexpr std::uint16_t win(int n) { return std::uint16_t(2 * n + 2); }   // n >= 0 (giveaway: win(0), no move)
constexpr std::uint16_t loss(int n) { return std::uint16_t(2 * n + 1); }
constexpr std::uint16_t win_value(int n) { return win(n); }    // where a local named win (a window) hides win()
constexpr bool is_win(std::uint16_t v) { return v != 0 && (v & 1) == 0; }
constexpr bool is_loss(std::uint16_t v) { return (v & 1) != 0; }
constexpr int plies(std::uint16_t v) { return (v - 1) >> 1; }
// the value of a position whose side to move has no move (no pieces included)
constexpr std::uint16_t no_move_value() { return GIVEAWAY ? win(0) : loss(0); }

enum : std::uint8_t { WDL_DRAW = 0, WDL_LOSS = 1, WDL_WIN = 2 };
constexpr std::uint8_t wdl_of(std::uint16_t v) { return v == 0 ? WDL_DRAW : is_loss(v) ? WDL_LOSS : WDL_WIN; }

// the better of two values for the side to move: the fastest win, else a draw, else the slowest loss
std::uint16_t better(std::uint16_t a, std::uint16_t b)
{
        auto const key = [](std::uint16_t v) { return is_win(v) ? 1000 - plies(v) : v == 0 ? 0 : -1000 + plies(v); };
        return key(a) >= key(b) ? a : b;
}

bool g_frontier = true;                                 // rounds from frontier bit planes (false: rtbgen's full scans)

// relaxed atomic access to the value array during the parallel passes
std::uint16_t load(std::uint16_t& x) { return std::atomic_ref<std::uint16_t>(x).load(std::memory_order_relaxed); }
void store(std::uint16_t& x, std::uint16_t v) { std::atomic_ref<std::uint16_t>(x).store(v, std::memory_order_relaxed); }

// ---------------------------------------------------------------- materials and files

// one of each pair of a material and its colour mirror, as in egdb_6x6 and strongly_solving_6x6/materials
// one of each pair of a material and its colour mirror (every material on a board without the colour mirror)
bool stored(Material m) { return !HAS_MIRROR || !(std::tuple(m.bm, m.wm, m.bk, m.wk) < std::tuple(m.wm, m.bm, m.wk, m.bk)); }

// The tree of a store, <dir> = <data>/<rules>/<board> (e.g. data/international/6x6), flat per kind of file; a material
// is named <np>-<wp>-<bp>-<wm>-<bm> (pieces, white pieces, black pieces, white men, black men, two digits each):
//   dtm/<name>.dtm               the probe file of the dtm (see "the probe files" below): the result, read by the search,
//                                by the gens of the materials that lead into it and by ver
//   wdl/<name>.wdl               the probe file of the outcome, from the same values
//   log/gen/<name>.log, .stats   the gen job's log (the Snakefile's) and with the option stats the stats file
//   log/ver/<name>.log, .ok      the ver job's log, and its marker once the probe files passed
// Nothing else: a build keeps the material in memory and writes its two probe files at the end.
std::string probe_name(Material m) { return std::format("{:02}-{:02}-{:02}-{:02}-{:02}", m.pieces(), m.wp(), m.bp(), m.wm, m.bm); }
std::string probe_path(std::string const& dir, Material m, std::string const& kind) { return dir + "/" + kind + "/" + probe_name(m) + "." + kind; }

// A material that is its own colour mirror (the same men and the same kings on both sides) holds every position twice:
// with Black to move it is the mirror image with White to move. Such a material is one-sided: one table while it is
// built and one sub-table per probe file. Whoever meets it with Black to move mirrors the position first
// (build_pos). EGDB_TWO_SIDED keeps both sides, as before; so does dual indexing (the two sides differ in order).
bool const g_two_sided = std::getenv("EGDB_TWO_SIDED") != nullptr;
bool one_sided(Material m) { return HAS_MIRROR && !g_two_sided && g_dual_index == 0 && m.wm == m.bm && m.wk == m.bk; }
int sides(Material m) { return one_sided(m) ? 1 : 2; }

std::string g_dir;
Material g_current{ -1, -1, -1, -1 };
DepthSink<std::uint16_t>* g_sink = nullptr;             // the material being built: its values (src/materials_6x6.hpp)

// Depths beyond one byte (escape tokens): the 8-bit sink holds a depth index d per position (1 + plies, 0 a draw). d
// below E is its own byte; else the byte is the token E + k with one extra byte x, and d = E + 240 k + x. E is 241
// (EGDB_DIRECT=k forces a smaller one, to test the tokens on small builds), so 15 tokens reach d = 3840.
constexpr int ZRANGE = 240;
int const g_esc = std::getenv("EGDB_DIRECT") ? std::clamp(std::atoi(std::getenv("EGDB_DIRECT")), 1, 255) : 241;
int max_depth_index(int esc) { return esc + ZRANGE * (255 - esc) + ZRANGE - 1; }

int g_threads = 1;                                              // the threads of this run
bool g_frozen = false;                                          // during the passes of a build: the probe files are only read
// The full files (full/<name>.full, every position: the capture positions and the draws too), on for build, tbver and
// plan unless EGDB_FULL=0: a gen reads the full files of the materials its moves lead into, and nothing else (a lookup is
// one read, never a capture search), and writes its own beside the final .dtm and .wdl; ver checks the full file against
// the moves and the final files against the full file. They are intermediate: the Snakefile removes one once every job
// that reads it is done. The other commands (probe, checkall, full) read the final files
bool g_full = false;
bool full_from_env() { char const* e = std::getenv("EGDB_FULL"); return !(e && *e == '0'); }

Material canonical(Material m) { return stored(m) ? m : mirror_of(m); }

// the stored materials that one move can lead into
std::vector<Material> successors_of(Material c)
{
        std::vector<Material> out;
        for (Material const m : successor_materials(c)) {
                if (!in_objective(m)) continue;                                 // breakthrough: a promotion ends the game
                Material const k = canonical(m);
                if (k != c && std::ranges::find(out, k) == out.end()) out.push_back(k);
        }
        return out;
}

int g_wdl = 0;                                                  // 3: wdl3, 2: wdl2, 4: wdlz (the wdl loops of dtc and dtz)

// a position as its material is stored: its mirror image in a material that is not stored, and when a one-sided material is met with Black to move
Pos build_pos(Pos const& p)
{
        Material const m = material_of(p);
        return !stored(m) || (p.stm == 1 && one_sided(m)) ? mirror(p) : p;
}

// in a one-sided material: the White-to-move index of the position that has index i with Black to move
std::uint64_t mirror_index(MatIndex const& mi, std::uint64_t i)
{
        Pos p;
        mi.pos(i, 1, p);
        return mi.index(mirror(p));
}

// The stored depth index d of a value, exact plies either way (the build works in plies: 2n win, 2n + 1 loss):
//   dtm        1 + n for a win or a loss in n plies, 0 a draw. A dtm win always takes an odd number of plies and a loss an
//              even number (giveaway: the other way round, WIN_PARITY), so d carries its class: a dtm build reads no wdl
//              file (as the cells of cell8, synthesis 7.5).
//   dtc, dtz   n for a win or a loss in n plies, 0 a draw; the sign from the wdl file of the same side to move (their wins
//              and losses can take the same number of plies).
// d below E is one byte; above, an escape token and an extra byte (see g_esc).
int to_depth(Metric mt, std::uint16_t v)
{
        if (v == 0) return 0;
        if (mt != Metric::dtm) return plies(v);
        if ((plies(v) % 2 == WIN_PARITY) != is_win(v)) { std::cerr << "dtm: a win or a loss of the wrong parity of plies (the objective's)" << std::endl; std::exit(1); }
        return 1 + plies(v);
}

std::uint16_t from_depth(Metric mt, int d, std::uint8_t r)    // r: the wdl of the same position (dtc, dtz)
{
        if (mt == Metric::dtm) return d == 0 ? std::uint16_t(0) : (d - 1) % 2 == WIN_PARITY ? win(d - 1) : loss(d - 1);
        if (r == WDL_DRAW) return 0;
        return r == WDL_WIN ? win(d) : loss(d);
}

// The 8-bit sink: the material's values as depth indices, a byte per slot and side to move (the White-to-move side only
// for a one-sided material), held in anonymous memory for the whole build (zero pages until touched); a depth beyond the
// direct range is an escape token and an extra byte, the extra byte in a second plane of the same shape (its pages
// touched only where there are escapes). At the end the probe files are written from it; ver fills one from a probe file.
// Concurrent writers and readers, no lock: each byte is a std::atomic_ref, and the token is stored with release after
// its extra byte and loaded with acquire before it, so a reader that sees a token also sees its extra byte.
class ByteSink final : public DepthSink<std::uint16_t>
{
        MatIndex const& mi_;
        AnonymousMemory mem_[2], extra_mem_[2];
        std::uint8_t* map_[2]{};                                // the depth index, or an escape token
        std::uint8_t* extra_[2]{};                              // the extra byte of an escape token
        std::size_t size_ = 0;
        std::atomic<bool> beyond_{ false };
        bool one_ = false;                                      // a one-sided material: the White-to-move side only
        bool twin_ = false;                                     // the current group's Black-to-move values: its twin's

        static std::uint8_t* plane(AnonymousMemory& m, std::size_t n, AnonymousOptions opt)
        {
                auto p = AnonymousMemory::allocate(n, opt);
                if (!p) { std::cerr << "bytes sink: " << p.error() << std::endl; std::exit(1); }
                m = std::move(*p);
                return m.data();
        }

        std::uint16_t value(int side, std::uint64_t i) const
        {
                if (one_ && side == 1) return value(0, mirror_index(mi_, i));
                std::uint8_t const b = std::atomic_ref<std::uint8_t>(map_[side][i]).load(std::memory_order_acquire);
                int d = b;
                if (b >= g_esc) {
                        std::uint8_t const x = std::atomic_ref<std::uint8_t>(extra_[side][i]).load(std::memory_order_relaxed);
                        d = g_esc + ZRANGE * (b - g_esc) + x;
                }
                return from_depth(Metric::dtm, d, 0);
        }

public:
        ByteSink(Material c, MatIndex const& mi) : mi_(mi), size_(mi.size), one_(one_sided(c))
        {
                for (int side = 0; side < (one_ ? 1 : 2); ++side) {
                        map_[side] = plane(mem_[side], size_, {});
                        extra_[side] = plane(extra_mem_[side], size_, { .noreserve = true });     // rarely touched: no swap reserved for it
                }
        }
        void begin_group(std::size_t, Group const& g) override { twin_ = g.twin >= 0; }
        void end_group() override {}
        // the planes as the engine's byte cells, when a cell's index is its slot: the whole material one group (all, or
        // a listed group of the one configuration of a material without men: dtz, whose man moves are exits, and the
        // finer granularities), no dual order, and a plane per table (one table: a one-sided material solved in one;
        // two: both sides stored). The engine then finalises each cell in place (put_slot over the cell it has just read)
        std::array<std::uint8_t*, 2> lend(Group const& g, int tables) const
        {
                if (!(g.all || g.configurations() == 1) || g.P != size_ || dual_side(0) || dual_side(1) || tables != (one_ ? 1 : 2)) return {};
                return { map_[0], map_[1] };
        }
        void put_slot(int side, std::uint64_t i, std::uint16_t v)
        {
                if (one_ && side == 1) return;                  // a loop that still solves both sides: the same values again
                int const d = to_depth(Metric::dtm, v);
                std::uint8_t b = std::uint8_t(d);
                if (d >= g_esc) {                                               // an escape token and its extra byte
                        if (d > max_depth_index(g_esc)) { beyond_.store(true, std::memory_order_relaxed); return; }
                        b = std::uint8_t(g_esc + (d - g_esc) / ZRANGE);
                        std::atomic_ref<std::uint8_t>(extra_[side][i]).store(std::uint8_t((d - g_esc) % ZRANGE), std::memory_order_relaxed);
                }
                std::atomic_ref<std::uint8_t>(map_[side][i]).store(b, std::memory_order_release);
        }
        void put(int side, std::uint64_t, Pos const& p, std::uint16_t v) override
        {
                if (!(one_ && side == 1)) put_slot(side, mi_.index(p), v);
                else if (twin_) put_slot(0, mi_.index(mirror(p)), v);   // its twin's White-to-move value (pair_twins)
        }
        std::uint16_t read(int side, Pos const& p) const override { return value(side, mi_.index(p)); }
        std::uint16_t at(int side, std::uint64_t slot) const override { return value(side, slot); }
        bool beyond() const { return beyond_.load(); }
        // the slots that hold an escape token (after the writers have finished)
        std::uint64_t tokens() const
        {
                std::uint64_t n = 0;
                for (auto const* m : map_) if (m) n += std::uint64_t(std::count_if(std::execution::par, m, m + size_, [](std::uint8_t b) { return b >= g_esc; }));
                return n;
        }
};

std::uint16_t probe_file_value(Pos const& p0, Pos const& p, Material m);        // the probe files (below)

// the value of a position for the side to move: the material being built from its sink, a finished one from its .dtm file
std::uint16_t probe(Pos const& p0)
{
        if ((p0.m[p0.stm] | p0.k[p0.stm]).empty()) return no_move_value();             // no pieces, no move
        Pos const p = build_pos(p0);
        Material const m = material_of(p);
        if (m == g_current) return g_sink->read(p.stm, p);
        return probe_file_value(p0, p, m);
}

// win, draw or loss of a position for the side to move (dtm: the class is in the value)
std::uint8_t probe_wdl(Pos const& p0) { return wdl_of(probe(p0)); }

// the objective's end of the game by a move: breakthrough's promotion wins for the side making it
bool wins_at_once(Pos const& p, Move const& mv) { return BREAKTHROUGH && is_promotion(p, mv); }

// the outcome of the position a move leads to, for its side to move
std::uint8_t next_wdl(Pos const& p, Move const& mv) { return wins_at_once(p, mv) ? std::uint8_t(WDL_LOSS) : probe_wdl(mv.next); }

// the value of a move for the side making it: after a goal move only the outcome counts
std::uint16_t move_value(Pos const& p, Move const& mv)
{
        if (wins_at_once(p, mv)) return win(1);
        if (goal_move(p, mv)) {
                std::uint8_t const r = probe_wdl(mv.next);
                return r == WDL_LOSS ? win(1) : r == WDL_WIN ? loss(1) : 0;
        }
        std::uint16_t const v = probe(mv.next);
        return is_loss(v) ? win(plies(v) + 1) : is_win(v) ? loss(plies(v) + 1) : 0;
}

// the value recomputed from the successors (for the checks)
std::uint16_t value_from_successors(Pos const& p)
{
        std::uint16_t best = no_move_value();
        bool first = true;
        for_each_move(pad_pos(p), [&](MoveRef const& m) {
                std::uint16_t const x = move_value(p, to_move(p, m));
                best = first ? x : better(best, x);
                first = false;
                return true;
        });
        return best;
}

// ---------------------------------------------------------------- one group in the 8-bit cell (synthesis 7.5)
//
// One byte per position and side to move, the statuses inside, rounds by scanning (rtbgen's scan mode), and
// value-preserving reductions: when the plies run past the window, the window's depth codes are written unchanged to a
// zstd snapshot (0 elsewhere) and collapse to WON or LOST, the last ply to FRONT_WIN or FRONT_LOSS (the previous ply of
// the next round). At the end the snapshots and the last window are overlaid into the sink. Codes:
//   0          undecided and lossable, its exits (if any) all lost by now; a draw at the end
//   1 .. 240   a depth in the current window: dtm one code per ply (the class is the parity), dtc and dtz two
//              (win, loss), so a window holds 240 or 120 plies (EGDB_CELL8_WINDOW=k plies forces a smaller window,
//              to test the reductions on small builds)
//   C_WON, C_LOST            decided in an earlier window
//   C_FRONT_WIN, C_FRONT_LOSS the last ply of the previous window
//   C_NOLOSE   undecided, cannot lose: an exit draws or wins
//   C_WAITING  undecided, lossable once its slowest losing exit is reached (its level in the eloss list)
//   C_DEFER    decided in pass 0 at a ply beyond the current window (dtm); recomputed when its window comes
//   C_CHANGED  a loss candidate of the current round (rtbgen's CHANGED): undecided and lossable, a predecessor of a win
//              of the previous ply; checked once, then a loss or back to 0
//   C_DRAWN    decided in pass 0 as a draw. Needed: the unmoves do not test compulsory capture, so a position whose
//              captures leave the group (no move inside) still turns up as a predecessor, and must not look undecided

bool g_cell8 = false;
constexpr std::uint8_t C_WON = 241, C_LOST = 242, C_FRONT_WIN = 243, C_FRONT_LOSS = 244, C_NOLOSE = 245,
                       C_WAITING = 246, C_DEFER = 247, C_DRAWN = 248, C_CHANGED = 249;

struct Snapshot { int window; std::vector<char> z; };

template<class ExecutionPolicy>
void solve_group_cell8(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        std::uint64_t const P = g.P, T = 2 * P;
        auto const pos = [&](std::uint64_t id) { return g.pos(id % P, int(id / P)); };
        bool const dtm = g_metric == Metric::dtm;
        int const cpp = dtm ? 1 : 2;                                    // codes per ply
        int WP = 240 / cpp;                                             // plies per window
        if (char const* e = std::getenv("EGDB_CELL8_WINDOW")) WP = std::clamp(std::atoi(e), 2, 240 / cpp);
        int w = 0;                                                      // the current window
        auto const encode = [&](std::uint16_t v, int win) {            // a value of window win -> its code
                int const o = plies(v) - WP * win;
                return std::uint8_t(dtm ? 1 + o : 1 + 2 * o + (is_loss(v) ? 1 : 0));
        };
        auto const decode = [&](std::uint8_t c, int win) -> std::uint16_t {
                int const o = dtm ? c - 1 : (c - 1) / 2, p = WP * win + o;
                bool const lost = dtm ? p % 2 == 0 : ((c - 1) & 1) != 0;
                return lost ? loss(p) : win_value(p);
        };
        std::vector<std::uint8_t> cell(T, 0);
        // fused rounds (EGDB_CELL8_FUSE=1, as rtbgen's iter): a loss found by a check marks its predecessors won at once,
        // so the next ply needs no sweep for it; the losses that no check finds (decided in pass 0, or re-encoded from
        // C_DEFER by a reduction) are kept in a bit plane, and only they are visited for the wins of the next ply
        static bool const fuse = std::getenv("EGDB_CELL8_FUSE") && std::string(std::getenv("EGDB_CELL8_FUSE")) != "0";
        Plane p0loss(fuse ? T : 0);
        auto const ld = [&](std::uint64_t id) { return std::atomic_ref<std::uint8_t>(cell[id]).load(std::memory_order_relaxed); };
        auto const st = [&](std::uint64_t id, std::uint8_t c) { std::atomic_ref<std::uint8_t>(cell[id]).store(c, std::memory_order_relaxed); };
        // f(q) for every cell q in [lo, hi) holding code c, 8 cells at a time: a word of 8 relaxed atomic byte loads
        // (load_word), its bytes equal to c found at once (the exact zero-byte test on word ^ c c c c c c c c), the rest
        // of the block byte by byte. A word is read before f runs on its cells; f writes only cells that do not hold c
        // before or after (a candidate it checks, other codes elsewhere), so the word is never stale for the test. The
        // blocks of for_blocks start on whole words.
        auto const load_word = [&](std::uint64_t q) {
                std::uint64_t w = 0;
                for (int i = 0; i < 8; ++i) w |= std::uint64_t(ld(q + std::uint64_t(i))) << (8 * i);
                return w;
        };
        auto const scan_eq = [&](std::uint64_t lo, std::uint64_t hi, std::uint8_t c, auto&& f) {
                constexpr std::uint64_t ones = 0x0101010101010101ull, low7 = 0x7f7f7f7f7f7f7f7full;
                std::uint64_t const pattern = ones * c;
                std::uint64_t q = lo;
                for (; q < hi && q % 8 != 0; ++q) if (ld(q) == c) f(q);
                for (; q + 8 <= hi; q += 8) {
                        std::uint64_t const x = load_word(q) ^ pattern;
                        std::uint64_t m = ~(((x & low7) + low7) | x | low7);    // the high bit of every zero byte of x
                        for (; m != 0; m &= m - 1) f(q + std::uint64_t(std::countr_zero(m)) / 8);
                }
                for (; q < hi; ++q) if (ld(q) == c) f(q);
        };

        // the value of a position whose moves all leave the group (pass 0, and again for a deferred one), or 0
        auto const exit_value = [&](Pos const& p, auto const& ml) -> std::uint16_t {
                int wn = INF, l = 0;
                bool drawn = false;
                for (auto const& mv : ml) {
                        std::uint16_t const x = move_value(p, mv);
                        if (is_win(x)) wn = std::min(wn, plies(x));
                        else if (is_loss(x)) l = std::max(l, plies(x));
                        else drawn = true;
                }
                return wn < INF ? win_value(wn) : drawn ? std::uint16_t(0) : loss(l);
        };

        // pass 0: decided positions get their code (or C_DEFER), the others a status; the exits by level in lists
        struct Entry { std::uint32_t level, id; };
        std::uint64_t const nblocks = num_blocks(T);
        std::vector<std::vector<Entry>> ewin_b(nblocks), eloss_b(nblocks);
        std::atomic<int> max_seed{ 0 };
        auto const t0 = std::chrono::steady_clock::now();
        for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                std::uint64_t const blk = lo / block_size;
                int ms = 0;
                for (std::uint64_t id = lo; id < hi; ++id) {
                        Pos const p = pos(id);
                        auto const i = std::uint32_t(id);
                        bool any = false, in = false, drawn = false;
                        int wn = INF, l = 0;
                        for_each_move(pad_pos(p), [&](MoveRef const& m) {      // a move inside needs no successor
                                any = true;
                                if (inside_ref(m)) { in = true; return true; }
                                std::uint16_t const x = move_value(p, to_move(p, m));
                                if (is_win(x)) wn = std::min(wn, plies(x));
                                else if (is_loss(x)) l = std::max(l, plies(x));
                                else drawn = true;
                                return true;
                        });
                        if (!any) { cell[id] = encode(loss(0), 0); if (fuse) p0loss.set_atomic(id); continue; }
                        if (!in) {                                      // decided
                                std::uint16_t const v = wn < INF ? win_value(wn) : drawn ? std::uint16_t(0) : loss(l);
                                if (v == 0) { cell[id] = C_DRAWN; continue; }
                                ms = std::max(ms, plies(v));
                                cell[id] = plies(v) < WP ? encode(v, 0) : C_DEFER;
                                if (fuse && is_loss(v)) p0loss.set_atomic(id);
                                continue;
                        }
                        if (wn < INF) { ewin_b[blk].push_back({ std::uint32_t(wn), i }); ms = std::max(ms, wn); }
                        if (drawn || wn < INF) { cell[id] = C_NOLOSE; continue; }
                        if (l > 0) { cell[id] = C_WAITING; eloss_b[blk].push_back({ std::uint32_t(l), i }); ms = std::max(ms, l); }
                }
                int cur = max_seed.load();
                while (ms > cur && !max_seed.compare_exchange_weak(cur, ms)) {}
        });
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();
        using List = std::vector<std::uint32_t>;
        auto const by_level = [&](std::vector<std::vector<Entry>>& parts) {
                std::vector<List> out(std::size_t(max_seed.load()) + 1);
                for (auto& v_ : parts) {
                        for (auto const& e : v_) out[e.level].push_back(e.id);
                        std::vector<Entry>().swap(v_);
                }
                return out;
        };
        std::vector<List> const ewin_at = by_level(ewin_b), eloss_at = by_level(eloss_b);
        auto const at = [&](std::vector<List> const& by, int n) -> List const& {
                static List const none;
                return n >= 0 && n < int(by.size()) ? by[std::size_t(n)] : none;
        };
        auto const for_list = [&](List const& l, auto&& f) {
                for_blocks(policy, l.size(), [&](std::uint64_t lo, std::uint64_t hi) { for (auto j = lo; j < hi; ++j) f(l[j]); });
        };
        auto const predecessors = [&](std::uint64_t q, auto&& f) {
                std::uint64_t const off = (1 - q / P) * P;
                for_each_inside_predecessor(g, pos(q), q % P, [&](std::uint64_t i) { f(off + i); });
        };

        // reduce: snapshot window w - 1 (its depth codes unchanged, 0 elsewhere), collapse it, enter window w
        std::vector<Snapshot> snaps;
        auto const reduce = [&]() {
                Snapshot s{ w - 1, {} };
                ZSTD_CCtx* cx = ZSTD_createCCtx();
                ZSTD_CCtx_setParameter(cx, ZSTD_c_compressionLevel, 1);
                ZSTD_CCtx_setParameter(cx, ZSTD_c_nbWorkers, is_parallel_policy<ExecutionPolicy> ? 4 : 0);
                constexpr std::size_t B = std::size_t(1) << 20;
                std::vector<std::uint8_t> stage(B);
                std::vector<char> out(ZSTD_CStreamOutSize());
                for (std::uint64_t lo = 0; lo < T; lo += B) {
                        std::size_t const n = std::size_t(std::min<std::uint64_t>(B, T - lo));
                        for (std::size_t j = 0; j < n; ++j) { std::uint8_t const c = cell[lo + j]; stage[j] = c >= 1 && c <= 240 ? c : 0; }
                        ZSTD_inBuffer in{ stage.data(), n, 0 };
                        bool const last = lo + n == T;
                        for (;;) {
                                ZSTD_outBuffer o{ out.data(), out.size(), 0 };
                                std::size_t const r = ZSTD_compressStream2(cx, &o, &in, last ? ZSTD_e_end : ZSTD_e_continue);
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                s.z.insert(s.z.end(), out.data(), out.data() + o.pos);
                                if (last ? r == 0 : in.pos == in.size) break;
                        }
                }
                ZSTD_freeCCtx(cx);
                snaps.push_back(std::move(s));
                int const last_ply = WP * w - 1;
                for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                        for (std::uint64_t id = lo; id < hi; ++id) {
                                std::uint8_t const c = cell[id];
                                if (c >= 1 && c <= 240) {
                                        std::uint16_t const v = decode(c, w - 1);
                                        cell[id] = plies(v) == last_ply ? (is_win(v) ? C_FRONT_WIN : C_FRONT_LOSS) : (is_win(v) ? C_WON : C_LOST);
                                } else if (c == C_FRONT_WIN) cell[id] = C_WON;
                                else if (c == C_FRONT_LOSS) cell[id] = C_LOST;
                                else if (c == C_DEFER) {                       // decided in pass 0: does it fall in window w?
                                        Pos const p = pos(id);
                                        std::uint16_t const v = exit_value(p, moves(p));
                                        if (plies(v) < WP * (w + 1)) { cell[id] = encode(v, w); if (fuse && is_loss(v)) p0loss.set_atomic(id); }
                                }
                        }
                });
        };

        // a code that is a win in fewer than n plies (WON and FRONT_WIN are wins of earlier windows)
        auto const win_below = [&](std::uint8_t c, int n) {
                if (c == C_WON || c == C_FRONT_WIN) return true;
                if (c < 1 || c > 240) return false;
                std::uint16_t const v = decode(c, w);
                return is_win(v) && plies(v) < n;
        };
        // rtbgen's CHANGED mark (default): the predecessors of the previous ply's wins are marked, then each candidate
        // is checked once, against all its successors (EGDB_CELL8_INLINE: check at every unmove instead, for comparison)
        static bool const mark_changed = std::getenv("EGDB_CELL8_INLINE") == nullptr;
        static bool const count_checks = std::getenv("EGDB_CELL8_COUNT") != nullptr;
        std::atomic<std::uint64_t> checks{ 0 };
        auto const mark_win = [&](std::uint64_t id, int n) {
                std::uint8_t const c = ld(id);
                if (c != 0 && c != C_NOLOSE && c != C_WAITING) return false;
                st(id, encode(win_value(n), w));
                return true;
        };
        std::atomic<bool> wins_ahead{ false };                          // fused: wins of the next ply already marked
        auto const check_loss = [&](std::uint64_t id, int n) {            // rtbgen's check_loss: lost in n?
                if (ld(id) != 0) return false;
                if (count_checks) checks.fetch_add(1, std::memory_order_relaxed);
                Pos const p = pos(id);
                std::uint64_t const gp = id % P, other = (1 - id / P) * P;
                bool const lost = for_each_move(pad_pos(p), [&](MoveRef const& m) {    // stops at the first move inside that does not lose
                        return !inside_ref(m) || win_below(ld(other + successor_index(g, p, gp, m)), n);
                });
                if (!lost) return false;
                st(id, encode(loss(n), w));
                if (fuse && (n + 1) % WP != 0) {                        // rtbgen's RETRO(mark_wins): the predecessors won in n + 1
                        // a predecessor may be a candidate of this ply not checked yet: it is won (it has a move to this
                        // loss), so it takes the win; the check sweep claims its candidates by a compare-and-swap and
                        // skips one that became a win meanwhile
                        bool any = false;
                        for_each_inside_predecessor(g, p, gp, [&](std::uint64_t i) {
                                auto cell_ref = std::atomic_ref<std::uint8_t>(cell[other + i]);
                                std::uint8_t c = cell_ref.load(std::memory_order_relaxed);
                                std::uint8_t const won = encode(win_value(n + 1), w);
                                while (c == 0 || c == C_NOLOSE || c == C_WAITING || c == C_CHANGED)
                                        if (cell_ref.compare_exchange_weak(c, won, std::memory_order_relaxed)) { any = true; break; }
                        });
                        if (any) wins_ahead.store(true, std::memory_order_relaxed);
                }
                return true;
        };
        // the time of each step of the rounds (summed over the plies), reported with the group
        double t_reduce = 0, t_unmove = 0, t_check = 0, t_win = 0;
        auto const timed = [](double& acc, auto&& f) { auto const s0 = std::chrono::steady_clock::now(); f(); acc += seconds_since(s0); };
        for (int n = 1;; ++n) {
                if (n % WP == 0) { ++w; timed(t_reduce, reduce); }
                std::atomic<bool> found{ false };
                auto const note = [&](bool b) { if (b) found.store(true, std::memory_order_relaxed); };
                note(wins_ahead.exchange(false));                       // fused: this ply's wins, marked by the last ply's checks
                bool const fused_prev = fuse && n % WP != 0;            // the last ply's checks marked this ply's wins
                // the codes of the previous ply n - 1 (dtm: a win only at an odd ply, a loss only at an even one)
                bool const front = (n - 1) / WP != w;
                bool const has_win = n > 1 && (!dtm || (n - 1) % 2 == 1), has_loss = !dtm || (n - 1) % 2 == 0;
                std::uint8_t const cw = has_win ? (front ? C_FRONT_WIN : encode(win_value(n - 1), w)) : 0;
                std::uint8_t const cl = has_loss ? (front ? C_FRONT_LOSS : encode(loss(n - 1), w)) : 0;
                // the wins in n (from the losses in n - 1, and the exits). Fused, they come first: a check of ply n marks
                // wins in n + 1 at once, and must not take a cell that is a win in n; and a position won in n is never
                // lost in n, nor do the checks of ply n need the wins of n
                auto const wins_in_n = [&] {
                        if (has_loss && fused_prev)                     // only the losses no check found
                                timed(t_win, [&] { p0loss.for_each_par(policy, [&](std::uint64_t q) {
                                        if (ld(q) == cl) predecessors(q, [&](std::uint64_t id) { note(mark_win(id, n)); });
                                }); });
                        else if (has_loss)
                                timed(t_win, [&] { for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                                        scan_eq(lo, hi, cl, [&](std::uint64_t q) { predecessors(q, [&](std::uint64_t id) { note(mark_win(id, n)); }); });
                                }); });
                        timed(t_win, [&] { for_list(at(ewin_at, n), [&](std::uint64_t id) { note(mark_win(id, n)); }); });
                };
                if (fuse) wins_in_n();
                for_list(at(eloss_at, n), [&](std::uint64_t id) { if (cell[id] == C_WAITING) cell[id] = 0; });
                if (has_win && mark_changed) {                                  // losses in n: mark, then check once
                        timed(t_unmove, [&] { for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                                scan_eq(lo, hi, cw, [&](std::uint64_t q) {
                                        predecessors(q, [&](std::uint64_t id) {
                                                std::uint8_t z = 0;
                                                std::atomic_ref<std::uint8_t>(cell[id]).compare_exchange_strong(z, C_CHANGED, std::memory_order_relaxed);
                                        });
                                });
                        }); });
                        timed(t_check, [&] { for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                                scan_eq(lo, hi, C_CHANGED, [&](std::uint64_t q) {
                                        if (fuse) {                     // claim it: a fused win may have taken it meanwhile
                                                std::uint8_t c = C_CHANGED;
                                                if (!std::atomic_ref<std::uint8_t>(cell[q]).compare_exchange_strong(c, 0, std::memory_order_relaxed)) return;
                                        } else st(q, 0);
                                        note(check_loss(q, n));
                                });
                        }); });
                } else if (has_win)
                        timed(t_check, [&] { for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {         // losses in n
                                scan_eq(lo, hi, cw, [&](std::uint64_t q) { predecessors(q, [&](std::uint64_t id) { note(check_loss(id, n)); }); });
                        }); });
                timed(t_check, [&] { for_list(at(eloss_at, n), [&](std::uint64_t id) { note(check_loss(id, n)); }); });
                if (!fuse) wins_in_n();
                if (!found && n > max_seed.load()) {
                        g_stats.levels = std::max(g_stats.levels, std::uint64_t(n));
                        break;
                }
        }

        auto const t_merge0 = std::chrono::steady_clock::now();
        // merge: all windows side by side, chunk by chunk (every snapshot stream-decompressed, the last window read from
        // the cells). A position's value is a transform-reduce over the windows: transform its byte in each window into
        // that window's value (0 where it is NOT_MINE, or not a depth code), reduce by keeping the non-zero one (exactly
        // one window decided it; 0 is the identity, and no decided value is 0)
        struct Window { std::uint8_t const* bytes; int window; };
        struct Stream { ZSTD_DCtx* dx; ZSTD_inBuffer in; std::vector<std::uint8_t> buf; };
        constexpr std::size_t B = std::size_t(1) << 20;
        std::uint64_t zbytes = 0;
        std::vector<Stream> streams;
        for (auto const& s : snaps) {
                zbytes += s.z.size();
                streams.push_back({ ZSTD_createDCtx(), { s.z.data(), s.z.size(), 0 }, std::vector<std::uint8_t>(B) });
        }
        std::vector<Window> windows(snaps.size() + 1);
        std::atomic<bool> deferred{ false };
        for (std::uint64_t base = 0; base < T; base += B) {
                std::size_t const n = std::size_t(std::min<std::uint64_t>(B, T - base));
                std::vector<std::size_t> ks(streams.size());                   // the snapshots' chunks, side by side
                std::iota(ks.begin(), ks.end(), std::size_t(0));
                auto const expand_block = [&](std::size_t k) {
                        ZSTD_outBuffer o{ streams[k].buf.data(), n, 0 };
                        while (o.pos < o.size) {
                                std::size_t const r = ZSTD_decompressStream(streams[k].dx, &o, &streams[k].in);
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                if (r == 0 && o.pos < o.size) { std::cerr << "zstd: snapshot too short" << std::endl; std::abort(); }
                        }
                        windows[k] = { streams[k].buf.data(), snaps[k].window };
                };
                std::for_each(policy, ks.begin(), ks.end(), expand_block);
                windows.back() = { cell.data() + base, w };                    // the last window: the cells themselves
                for_blocks(policy, n, [&](std::uint64_t lo, std::uint64_t hi) {
                        for (std::uint64_t j = lo; j < hi; ++j) {
                                std::uint16_t const v = std::transform_reduce(windows.begin(), windows.end(), std::uint16_t(0),
                                        [](std::uint16_t a, std::uint16_t b) { return a != 0 ? a : b; },
                                        [&](Window const& x) -> std::uint16_t {
                                                std::uint8_t const c = x.bytes[j];
                                                return c >= 1 && c <= 240 ? decode(c, x.window) : std::uint16_t(0);
                                        });
                                std::uint64_t const id = base + j;
                                if (v != 0) sink.put(int(id / P), id % P, pos(id), v);
                                else if (cell[id] == C_DEFER) deferred = true;
                        }
                });
        }
        for (auto& st : streams) ZSTD_freeDCtx(st.dx);
        if (deferred) { std::cerr << "cell8: a deferred position was never reached" << std::endl; std::abort(); }
        g_stats.frontier += zbytes;                             // cell8: the bytes of the snapshots
        if (count_checks) std::cout << "cell8: " << checks.load() << " loss checks for " << T << " positions" << std::endl;
        g_stats.rounds += seconds_since(t1);
        std::cout << "cell8 steps: unmoves " << t_unmove << " s, loss checks " << t_check << " s, win marking " << t_win
                  << " s, reductions " << t_reduce << " s, merge " << seconds_since(t_merge0) << " s (dual index " << g_dual_index << ", fused " << fuse << ")" << std::endl;
        if (!snaps.empty())
                std::cout << "cell8: group of " << T << " positions, " << snaps.size() << " reductions, snapshots " << zbytes << " bytes" << std::endl;
}

// ---------------------------------------------------------------- one group in rtbgen's sweeps (DTM, one window)
//
// rtbgen's iteration (Ronald de Man's DTZ50 generator) carried over to DTM: one byte per position in each colour
// (table_w, table_b), one sweep per ply over one colour (white at even plies, black at odd), the loss depth computed
// from the successors' codes, and rtbgen's tbl dispatch on the code. The codes are rtbgenp's (his generator with pawns;
// our men are his pawns), his values and order, and his names but for his PAWN_WIN and PAWN_DRAW: here any move out of
// the group can win or draw, a promotion as well as a man move, hence EXIT_WIN and EXIT_DRAW. Wins from the bottom up,
// losses from the top down:
//   CAPT_WIN    1           (not used: a capture win has a depth here, a WIN_IN_ONE + k)
//   EXIT_WIN    2           a move out of the group wins and moves inside remain: a provisional win, its depth in
//                           the snapshot (below); a faster win replaces it
//   WIN_IN_ONE + k          a win in 2k + 1 plies (3 ... 125: 245 plies)
//   MATE - k                a loss in 2k plies (249 ... 126: 246 plies; MATE: no moves)
//   CAPT_DRAW   0xfa        decided in pass 0 as a draw (all its moves leave the group)
//   EXIT_DRAW   0xfb        undecided, cannot lose: a move out of the group draws
//   CAPT_CLOSS  0xfc        (not used: no 50-move rule)
//   CHANGED     0xfd        a loss candidate
//   UNKNOWN     0xfe        undecided; a draw at the end
//   BROKEN      0xff        (not used: the index has no broken slots)
// In DTM a win and a loss of the same ply never coexist (wins are odd, losses even), so a code covers two plies, and
// the two classes grow toward each other in step: 245 plies of window. rtbgen's LOSS_IN_ONE (0xf8, a loss in 1) has
// no DTM counterpart: 0xf8 is MATE - 1, a loss in 2.
//
// Ply p sweeps colour p mod 2, and each of its cells is read once:
//   CHANGED          rtbgen's check_loss: every move inside to an opened win (one of at most p - 1 plies); the depth e
//                    is 1 + the slowest of them, or the slowest losing exit. A loss in time (e <= p) marks its
//                    predecessors won in e + 1 at once (rtbgen's RETRO(mark_wins)); a deeper one (a slow losing exit)
//                    waits for its own ply, as the losses of pass 0 do
//   a loss of the sweep's even depth (p or p - 1), written by pass 0 or by an early check: its predecessors won
//                    (rtbgen's tbl[MATE] = 3 and mark_win_in_1, at any depth)
//   a win of the sweep's odd depth (p or p - 1): its predecessors UNKNOWN -> CHANGED (rtbgen's mark_changed); and a
//                    EXIT_WIN of that depth becomes a WIN_IN_ONE + k (it is final now) and does the same
// So every loss marks its predecessors exactly once, at its ply, and a win written then is final: a faster one comes
// from a shallower loss, marked at an earlier ply. The win marking writes only over UNKNOWN, CHANGED, EXIT_DRAW and
// EXIT_WIN; no win is ever replaced. That is what makes the unmoves safe without a test of compulsory capture: a
// position with a capture (decided in pass 0) can turn up as a predecessor, but it holds a decided code. A check
// never needs an EXIT_WIN's depth: an EXIT_WIN still in the table is no opened win yet (its own sweep, earlier, would
// have made it a WIN).
//
// The snapshot: pass 0 writes the depths of its EXIT_WINs per colour and per block of the sweeps (one byte per
// position, zstd), with a mask of the depths in each block; the sweep of a colour expands only the blocks with a
// EXIT_WIN of its depth, in step with its own blocks. The sweeps end past the deepest value written.
namespace rtb {
constexpr std::uint8_t ILLEGAL = 0, CAPT_WIN = 1, EXIT_WIN = 2, WIN_IN_ONE = 3, LOSS_IN_ONE = 0xf8, MATE = 0xf9,
                       CAPT_DRAW = 0xfa, EXIT_DRAW = 0xfb, CAPT_CLOSS = 0xfc, CHANGED = 0xfd, UNKNOWN = 0xfe, BROKEN = 0xff;
// the depth codes: in DTM one code per two plies (wins odd, losses even); in DTZ and DTC one per ply and class (no
// parity: rtbgen's DTZ layout, a win in d is WIN_IN_ONE + d - 1, a loss in d is MATE - d)
struct DepthCodes {
        bool dtm;
        int max_win, max_loss;
        bool won(std::uint8_t c) const { return c >= WIN_IN_ONE && c <= win_code(max_win); }
        bool lost(std::uint8_t c) const { return c >= loss_code(max_loss) && c <= MATE; }
        int win_depth(std::uint8_t c) const { return dtm ? 2 * (c - WIN_IN_ONE) + 1 : c - WIN_IN_ONE + 1; }
        int loss_depth(std::uint8_t c) const { return dtm ? 2 * (MATE - c) : MATE - c; }
        std::uint8_t win_code(int d) const { return std::uint8_t(dtm ? WIN_IN_ONE + (d - 1) / 2 : WIN_IN_ONE + d - 1); }
        std::uint8_t loss_code(int d) const { return std::uint8_t(dtm ? MATE - d / 2 : MATE - d); }
};
constexpr DepthCodes dtm_codes{ true, 245, 246 }, dtz_codes{ false, 123, 122 };  // DTM: 125 / 126; DTZ: 125 / 127
// The gen log's passes (see the engine's sweeps): aligned columns, thousands separators (thousands, above), each line
// flushed when written so that `tail -f` follows a build
inline std::string date_time()
{
        std::time_t const now = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &now);
#else
        localtime_r(&now, &tm);         // (glibc's std::localtime reads the time zone file again at every call)
#endif
        char buf[32];
        std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
        return buf;
}

class PassLog
{
        int tables_;
        bool on_;                       // off: the counts only (a small group)
        std::uint64_t decided_ = 0, capture_draws_ = 0;
        static void put(std::string const& line) { std::fputs(line.c_str(), stdout); std::fputc('\n', stdout); std::fflush(stdout); }
        static std::string line(std::string const& pass, int stm, char dir, std::string const& plies, std::uint64_t scanned, std::uint64_t losses, std::uint64_t wins, double s)
        {
                char buf[256];
                std::snprintf(buf, sizeof buf, "%s %5s %4s %4c %7s %15s %15s %15s %10.3f %13s", date_time().c_str(), pass.c_str(), stm ? "B" : "W", dir, plies.c_str(),
                              thousands(scanned).c_str(), thousands(losses).c_str(), thousands(wins).c_str(), s, thousands(std::uint64_t(double(scanned) / std::max(s, 1e-6))).c_str());
                return buf;
        }
public:
        explicit PassLog(int tables, bool on = true) : tables_(tables), on_(on)
        {
                if (!on_) return;
                char buf[256];
                std::snprintf(buf, sizeof buf, "%-19s %5s %4s %4s %7s %15s %15s %15s %10s %13s", "date       time", "pass", "stm", "dir", "plies", "scanned", "losses", "wins", "s", "pos/s");
                put(buf);
        }
        void pass0(int stm, std::uint64_t scanned, std::uint64_t losses, std::uint64_t wins, std::uint64_t draws, double s)
        {
                decided_ += losses + wins + draws; capture_draws_ += draws;
                if (on_) put(line("0", stm, 'F', "exits", scanned, losses, wins, s) + "  (" + thousands(draws) + " capture draws)");
        }
        // every sweep, those that decide nothing too; plies: the depths it decides (losses of the side to move / wins of the
        // other side), N/A for the closing sweeps (beyond the deepest value: nothing left to decide)
        void sweep(int pass, int stm, bool forward, std::string const& plies, std::uint64_t scanned, std::uint64_t losses, std::uint64_t wins, double s)
        {
                decided_ += losses + wins;
                if (on_) put(line(std::to_string(pass), stm, forward ? 'F' : 'R', plies, scanned, losses, wins, s));
        }
        // passes: pass 0 and the sweeps; closing: the sweeps among them that only confirm nothing is left; deepest: the
        // deepest value in plies (-1: no depths)
        void done(int passes, int closing, int deepest, std::uint64_t positions, double s)
        {
                if (!on_) return;
                std::uint64_t const draws = positions - decided_ + capture_draws_;
                put(date_time() + " done: " + std::to_string(passes) + " passes (pass 0 and " + std::to_string(passes - 1) + " sweeps, the last " + std::to_string(closing)
                    + " closing)" + (deepest >= 0 ? ", deepest value " + std::to_string(deepest) + " plies" : std::string()) + ", " + thousands(positions) + " positions ("
                    + std::to_string(tables_) + (tables_ == 1 ? " table" : " tables") + "), " + thousands(decided_ - capture_draws_) + " won or lost, " + thousands(draws)
                    + " drawn (" + thousands(capture_draws_) + " with a capture), " + duration(s));
        }
};

inline thread_local std::uint64_t wins_written = 0;             // per thread: wins written by the current block
inline thread_local std::uint64_t wins_new = 0;                 // per thread: of those, positions not known to be won before (the log)
enum class Dir { retro, forward };
}

// zstd with one context per thread, made once: ZSTD_compress and ZSTD_decompress make and free a context per call,
// a cost that a small group (a configuration, a few dozen positions) pays per block in pass 0 and per sweep
std::size_t zcompress(void* dst, std::size_t cap, void const* src, std::size_t n, int level)
{
        thread_local std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> const cx(ZSTD_createCCtx(), &ZSTD_freeCCtx);
        return ZSTD_compressCCtx(cx.get(), dst, cap, src, n, level);
}
std::size_t zdecompress(void* dst, std::size_t cap, void const* src, std::size_t n)
{
        thread_local std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> const dx(ZSTD_createDCtx(), &ZSTD_freeDCtx);
        return ZSTD_decompressDCtx(dx.get(), dst, cap, src, n);
}

bool g_rtb = false;

template<class ExecutionPolicy>
void solve_group_rtb(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        using namespace rtb;
        bool const dtm = g_metric == Metric::dtm;               // DTZ, DTC: every exit has depth 1 (no EXIT_WIN, no snapshot)
        DepthCodes Z = dtm ? dtm_codes : dtz_codes;
        if (char const* e = std::getenv("EGDB_RTB_WINDOW"); e && *e) {   // a smaller window (plies), to test the reductions
                int const k = std::max(6, std::atoi(e));
                Z.max_win = std::min(Z.max_win, k - (dtm ? 1 - k % 2 : 0));
                Z.max_loss = std::min(Z.max_loss, k - (dtm ? k % 2 : 0));
        }
        // The window: the codes hold depth - base (base even, so that DTM keeps its parity). Below the base a value is
        // WON or LOST (its depth in a snapshot); beyond the window WIN_LATER or LOSS_LATER (DTM: re-evaluated from its
        // exits at a reduction). These four reuse codes rtbgen does not need here: CAPT_WIN, CAPT_CLOSS, ILLEGAL, BROKEN
        constexpr std::uint8_t WON = CAPT_WIN, LOST = CAPT_CLOSS, WIN_LATER = ILLEGAL, LOSS_LATER = BROKEN;
        int base = 0;
        auto const in_win = [&](int d) { return d - base >= 1 && d - base <= Z.max_win; };       // a win's offset is at least 1
        auto const in_loss = [&](int d) { return d >= base && d - base <= Z.max_loss; };
        auto const won = [&](std::uint8_t c) { return c == WON || Z.won(c); };
        auto const lost = [&](std::uint8_t c) { return c == LOST || Z.lost(c); };
        auto const win_depth = [&](std::uint8_t c) { return c == WON ? 0 : Z.win_depth(c) + base; };      // WON: older than any
        auto const loss_depth = [&](std::uint8_t c) { return Z.loss_depth(c) + base; };
        auto const win_code = [&](int d) { return in_win(d) ? Z.win_code(d - base) : WIN_LATER; };
        auto const loss_code = [&](int d) { return in_loss(d) ? Z.loss_code(d - base) : LOSS_LATER; };
        std::uint64_t const P = g.P, T = 2 * P, NB = num_blocks(P);     // table_w = [0, P), table_b = [P, 2P)
        auto const pos = [&](std::uint64_t id) { return g.pos(id % P, int(id / P)); };
        std::vector<std::uint8_t> table(T, UNKNOWN);
        auto const ld = [&](std::uint64_t id) { return std::atomic_ref<std::uint8_t>(table[id]).load(std::memory_order_relaxed); };
        std::vector<std::vector<char>> snapz[2];                // per colour and block: the EXIT_WIN depths (16 bits), zstd
        std::vector<std::array<std::uint64_t, 4>> snap_mask[2]; // per colour and block: their depths mod 256
        std::vector<std::uint8_t> snap_has[2];                  // per colour: the depths mod 256 that occur
        std::atomic<std::uint64_t> snap_bytes{ 0 };
        constexpr int HMAX = 4096;
        std::vector<std::uint64_t> hist[2] = { std::vector<std::uint64_t>(HMAX), std::vector<std::uint64_t>(HMAX) };   // pass 0's wins by depth
        std::atomic<int> max_depth{ 0 };                        // the deepest value written, EXIT_WINs included
        auto const note_depth = [&](int d) {
                int cur = max_depth.load(std::memory_order_relaxed);
                while (d > cur && !max_depth.compare_exchange_weak(cur, d, std::memory_order_relaxed)) {}
        };
        // rtbgen's SET_WIN_VALUE, over the undecided. DTZ and DTC also over a slower win: a sweep marks the wins of two
        // loss depths (p - 1 and p), and a win in p + 1 may reach a cell before its win in p does. Safe there: every win
        // decided in pass 0 is a win in 1 (an exit), the fastest, so no fake predecessor's value is ever replaced
        auto const set_win_value = [&](std::uint64_t id, std::uint8_t v) {
                std::atomic_ref<std::uint8_t> a(table[id]);
                std::uint8_t c = a.load(std::memory_order_relaxed);
                while (c == UNKNOWN || c == CHANGED || c == EXIT_DRAW || c == EXIT_WIN || (!dtm && Z.won(c) && Z.win_depth(c) > Z.win_depth(v)))
                        if (a.compare_exchange_weak(c, v, std::memory_order_relaxed)) { ++wins_written; return; }
        };
        auto const set_changed = [&](std::uint64_t id) {                        // rtbgen's SET_CHANGED
                std::uint8_t c = UNKNOWN;
                std::atomic_ref<std::uint8_t>(table[id]).compare_exchange_strong(c, CHANGED, std::memory_order_relaxed);
        };
        auto const retro = [&](std::uint64_t id, Pos const& p, auto&& f) {     // rtbgen's RETRO: the predecessors
                std::uint64_t const other = (1 - id / P) * P;
                for_each_inside_predecessor(g, p, id % P, [&](std::uint64_t i) { f(other + i); });
        };
        auto const mark_wins = [&](std::uint64_t id, Pos const& p, int e) {    // a loss in e: its predecessors won in e + 1
                note_depth(e + 1);
                std::uint8_t const v = win_code(e + 1);
                if (v == WIN_LATER) { std::cerr << "rtb: a win in " << e + 1 << " beyond the window" << std::endl; std::abort(); }
                retro(id, p, [&](std::uint64_t u) { set_win_value(u, v); });
        };
        auto const exits_value = [&](Pos const& p) -> std::uint16_t {          // the value through the exits alone
                int wn = INF, l = 0;
                bool drawn = false;
                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        if (inside_ref(m)) return true;
                        std::uint16_t const x = move_value(p, to_move(p, m));
                        if (is_win(x)) wn = std::min(wn, plies(x));
                        else if (is_loss(x)) l = std::max(l, plies(x));
                        else drawn = true;
                        return true;
                });
                return wn < INF ? win_value(wn) : drawn ? std::uint16_t(0) : loss(l);
        };

        // pass 0, colour by colour (its blocks are the blocks of the sweeps, for the snapshot)
        auto const t0 = std::chrono::steady_clock::now();
        for (int col = 0; col < 2; ++col) {
                snapz[col].resize(NB);
                snap_mask[col].assign(NB, {});
                snap_has[col].assign(256, 0);
                for_blocks(policy, P, [&](std::uint64_t lo0, std::uint64_t hi0) {
                        int md = 0;
                        std::uint64_t const lo = std::uint64_t(col) * P + lo0, hi = std::uint64_t(col) * P + hi0;
                        std::vector<std::uint16_t> sdepth;      // this block's EXIT_WIN depths
                        std::vector<std::pair<int, std::uint32_t>> wins_by_depth;
                        for (std::uint64_t id = lo; id < hi; ++id) {
                                Pos const p = pos(id);
                                bool any = false, in = false, drawn = false;
                                int wn = INF, l = 0;
                                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                                        any = true;
                                        if (inside_ref(m)) { in = true; return true; }
                                        std::uint16_t const x = move_value(p, to_move(p, m));
                                        if (is_win(x)) wn = std::min(wn, plies(x));
                                        else if (is_loss(x)) l = std::max(l, plies(x));
                                        else drawn = true;
                                        return true;
                                });
                                if (!any) { table[id] = MATE; continue; }
                                if (wn < INF) {
                                        md = std::max(md, wn);
                                        if (wn < HMAX) wins_by_depth.push_back({ wn, 1 });
                                        if (!in || !dtm) { table[id] = win_code(wn); continue; }   // decided (DTZ, DTC: a win in 1)
                                        table[id] = EXIT_WIN;                               // provisional
                                        if (sdepth.empty()) sdepth.assign(hi - lo, 0);
                                        sdepth[id - lo] = std::uint16_t(wn);
                                        snap_mask[col][lo0 / block_size][std::size_t(wn % 256) / 64] |= std::uint64_t(1) << (wn % 64);
                                        std::atomic_ref<std::uint8_t>(snap_has[col][std::size_t(wn % 256)]).store(1, std::memory_order_relaxed);
                                        continue;
                                }
                                if (!in) {
                                        if (drawn) table[id] = CAPT_DRAW;
                                        else { table[id] = loss_code(l); md = std::max(md, l + 1); }
                                        continue;
                                }
                                if (drawn) table[id] = EXIT_DRAW;       // else UNKNOWN: its exits (if any) all lose
                        }
                        note_depth(md);
                        for (auto const& [d, n] : wins_by_depth) std::atomic_ref<std::uint64_t>(hist[col][std::size_t(d)]).fetch_add(n, std::memory_order_relaxed);
                        if (!sdepth.empty()) {
                                auto& z = snapz[col][lo0 / block_size];
                                z.resize(ZSTD_compressBound(sdepth.size() * 2));
                                z.resize(zcompress(z.data(), z.size(), sdepth.data(), sdepth.size() * 2, 1));
                                snap_bytes.fetch_add(z.size(), std::memory_order_relaxed);
                        }
                });
        }
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();

        // rtbgen's check_loss: every move inside to an opened win; the depth from the slowest of them and of the exits
        auto const check_loss = [&](std::uint64_t q, int ply) {
                Pos const p = pos(q);
                std::uint64_t const gp = q % P, other = (1 - q / P) * P;
                int worst = 0;
                bool const all = for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        if (!inside_ref(m)) return true;
                        std::uint8_t const c = ld(other + successor_index(g, p, gp, m));
                        if (!won(c) || win_depth(c) > ply - 1) return false;
                        worst = std::max(worst, win_depth(c));
                        return true;
                });
                if (!all) { table[q] = UNKNOWN; return; }
                int e = worst + 1;
                if (dtm)                                                // DTZ, DTC: a losing exit takes 1 ply, never the slowest
                        for_each_move(pad_pos(p), [&](MoveRef const& m) {      // the exits all lose (else pass 0 wrote a win or EXIT_DRAW)
                                if (!inside_ref(m)) e = std::max(e, plies(move_value(p, to_move(p, m))));
                                return true;
                        });
                table[q] = loss_code(e);
                if (e <= ply) mark_wins(q, p, e);                       // in time; a deeper loss waits for its ply
                else note_depth(e + 1);
        };

        // the reductions: a new base just behind the ply; the depths below it go to a snapshot (their codes as they are,
        // ILLEGAL = 0 elsewhere, zstd per block) and become WON or LOST; the others are re-encoded; the LATER ones are
        // re-evaluated from their exits (DTM: a loss through a slow exit, or a decision of pass 0 beyond the window)
        struct Snapshot { int base; std::vector<std::vector<char>> chunk; };      // chunk per (colour, block)
        std::vector<Snapshot> snaps;
        double t_reduce = 0;
        auto const reduce = [&](int nb) {
                auto const tr = std::chrono::steady_clock::now();
                Snapshot sn{ base, std::vector<std::vector<char>>(2 * NB) };
                int const old = base;
                DepthCodes const Zc = Z;
                for (int col = 0; col < 2; ++col)
                        for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                                std::uint64_t const b0 = std::uint64_t(col) * P;
                                std::array<std::uint8_t, block_size> stage{};
                                bool any = false;
                                for (std::uint64_t q = b0 + lo; q < b0 + hi; ++q) {
                                        std::uint8_t const c = table[q];
                                        if (Zc.won(c)) {
                                                int const d = Zc.win_depth(c) + old;
                                                if (d <= nb) { stage[q - b0 - lo] = c; any = true; table[q] = WON; }      // offset 0 is no win code
                                                else table[q] = Zc.win_code(d - nb);
                                        } else if (Zc.lost(c)) {
                                                int const d = Zc.loss_depth(c) + old;
                                                if (d < nb) { stage[q - b0 - lo] = c; any = true; table[q] = LOST; }
                                                else table[q] = Zc.loss_code(d - nb);
                                        } else if (c == WIN_LATER || c == LOSS_LATER) {
                                                std::uint16_t const v = exits_value(pos(q));
                                                int const d = plies(v);
                                                bool const fits = is_win(v) ? d - nb >= 1 && d - nb <= Zc.max_win : d >= nb && d - nb <= Zc.max_loss;
                                                if (fits) table[q] = is_win(v) ? Zc.win_code(d - nb) : Zc.loss_code(d - nb);
                                        }
                                }
                                if (!any) return;
                                auto& z = sn.chunk[std::size_t(col) * NB + lo / block_size];
                                z.resize(ZSTD_compressBound(hi - lo));
                                z.resize(zcompress(z.data(), z.size(), stage.data(), hi - lo, 1));
                        });
                base = nb;
                snaps.push_back(std::move(sn));
                t_reduce += seconds_since(tr);
        };

        // the sweeps, each retrograde (only the CHANGED cells are checked) or forward (every undecided cell is checked,
        // UNKNOWN or CHANGED). A sweep of X decides the direction of the next sweep of Y: forward when that is cheaper by
        // egdb_6x6's estimate, c_f U_Y < alpha F, with U_Y the undecided cells of Y (counted by Y's last scan) and F the
        // wins of X this sweep marks from (written into X by Y's last sweep, and those of pass 0 of this depth). Then X
        // marks no candidates for Y. EGDB_RTB_DIR = retro, forward or auto (default); EGDB_RTB_ALPHA (default 2:
        // measured on 6x6 checkers 03-04-01-02, retrograde 48.7 ns per win of F, forward 24.9 ns per undecided cell)
        static int const dir_mode = [] {
                std::string const e = std::getenv("EGDB_RTB_DIR") ? std::getenv("EGDB_RTB_DIR") : "auto";
                return e == "retro" ? 0 : e == "forward" ? 1 : 2;
        }();
        static double const alpha = std::getenv("EGDB_RTB_ALPHA") ? std::atof(std::getenv("EGDB_RTB_ALPHA")) : 2.0;
        static bool const trace = std::getenv("EGDB_RTB_TRACE") != nullptr;
        Dir dir_next[2] = { dir_mode == 1 ? Dir::forward : Dir::retro, dir_mode == 1 ? Dir::forward : Dir::retro };
        std::uint64_t undecided[2] = { P, P };                  // as counted by each colour's last scan
        std::uint64_t wins_into[2] = { 0, 0 };                  // wins written into each colour by the other's last sweep
        int forward_sweeps = 0;
        int ply = 0;
        for (; ply <= max_depth.load() + 2; ++ply) {
                // the window must hold this sweep's depths: wins and losses of p - 1 and p, and the wins in p + 1 it writes
                // DTM: the wins of p - 2 are done (one depth per sweep); DTZ, DTC: a check may still need a win of p - 2
                if (!in_win(ply + 1) || !in_loss(ply)) reduce(std::max(base, (ply - (dtm ? 2 : 4)) & ~1));
                auto const ts = std::chrono::steady_clock::now();
                int const col = ply % 2, opp = 1 - col;
                std::uint64_t const base0 = std::uint64_t(col) * P;
                // this sweep's own losses and wins: DTM one depth each (by parity), DTZ and DTC both p - 1 and p
                int const de = col ? ply - 1 : ply, dw = col ? ply : ply - 1;
                int const de2 = dtm ? de : ply, dw2 = dtm ? dw : ply;   // DTZ, DTC: de = dw = p - 1 is the other depth
                int const de1 = dtm ? de : ply - 1, dw1 = dtm ? dw : ply - 1;
                auto const lcode = [&](int d) { return d >= 0 && in_loss(d) ? loss_code(d) : UNKNOWN; };
                auto const wcode = [&](int d) { return d >= 1 && in_win(d) ? win_code(d) : UNKNOWN; };
                std::uint8_t const cl = lcode(de1), cl2 = lcode(de2), cw = wcode(dw1), cw2 = wcode(dw2);
                bool const has_w = cw != UNKNOWN, has_w2 = cw2 != UNKNOWN;
                bool const read_snap = dtm && has_w && snap_has[col][std::size_t(dw % 256)] != 0;
                Dir const dir = dir_next[col];
                std::uint64_t const F = wins_into[col] + (has_w && dw1 < HMAX ? hist[col][std::size_t(dw1)] : 0)
                                      + (!dtm && has_w2 && dw2 < HMAX ? hist[col][std::size_t(dw2)] : 0);
                if (dir_mode == 2) dir_next[opp] = double(undecided[opp]) < alpha * double(F) ? Dir::forward : Dir::retro;
                bool const mark = dir_next[opp] == Dir::retro;  // the next sweep of the other colour needs the candidates
                bool const fwd = dir == Dir::forward;
                forward_sweeps += fwd;
                std::atomic<std::uint64_t> undecided_now{ 0 }, wins_now{ 0 };
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::uint16_t sbuf[block_size];         // this block's EXIT_WIN depths, when needed
                        bool sb = false;
                        if (read_snap && (snap_mask[col][lo / block_size][std::size_t(dw % 256) / 64] >> (dw % 64) & 1)) {
                                auto const& z = snapz[col][lo / block_size];
                                std::size_t const r = zdecompress(sbuf, (hi - lo) * 2, z.data(), z.size());
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                sb = true;
                        }
                        // 8 cells at a time: the bytes to handle found at once (the exact zero-byte test), the others
                        // skipped. Only this cell's own loop writes this colour, so a word read stays valid for the cells
                        // after the one being handled
                        std::uint8_t const k_cl = cl, k_cl2 = cl2, k_cw = mark ? cw : CHANGED, k_cw2 = mark ? cw2 : CHANGED, k_cv = cw,
                                           k_pw = sb ? EXIT_WIN : CHANGED;
                        std::uint8_t const k_un = fwd ? UNKNOWN : CHANGED;
                        int const k_dw = dw, k_ply = ply;
                        bool const k_mark = mark;
                        std::uint8_t* const cells = table.data();
                        constexpr std::uint64_t ones = 0x0101010101010101ull, low7 = 0x7f7f7f7f7f7f7f7full;
                        auto const zero_bytes = [](std::uint64_t x) { return ~(((x & low7) + low7) | x | low7); };
                        std::uint64_t const p_ch = ones * CHANGED, p_un = ones * UNKNOWN, p_cl = ones * k_cl, p_cl2 = ones * k_cl2,
                                            p_cw = ones * k_cw, p_cw2 = ones * k_cw2, p_pw = ones * k_pw, p_hu = ones * k_un;
                        auto const handle = [&](std::uint64_t q) {
                                std::uint8_t const c = cells[q];
                                if (c == CHANGED || c == k_un) check_loss(q, k_ply);
                                else if (c == UNKNOWN) return;
                                else if (c == k_cl || c == k_cl2) mark_wins(q, pos(q), loss_depth(c));
                                else if (c == k_cw || c == k_cw2) retro(q, pos(q), set_changed);
                                else if (sb && c == EXIT_WIN && sbuf[q - base0 - lo] == k_dw) {  // final now
                                        cells[q] = k_cv;
                                        if (k_mark) retro(q, pos(q), set_changed);
                                }
                        };
                        wins_written = 0;
                        std::uint64_t und = 0;
                        std::uint64_t q = base0 + lo, end = base0 + hi;
                        for (; q < end && q % 8 != 0; ++q) { und += cells[q] == UNKNOWN || cells[q] == CHANGED; handle(q); }
                        for (; q + 8 <= end; q += 8) {
                                std::uint64_t w;
                                std::memcpy(&w, cells + q, 8);
                                std::uint64_t const zc = zero_bytes(w ^ p_ch), zu = zero_bytes(w ^ p_un);
                                und += std::uint64_t(std::popcount(zc | zu));
                                std::uint64_t m = zc | zero_bytes(w ^ p_hu) | zero_bytes(w ^ p_cl) | zero_bytes(w ^ p_cl2) | zero_bytes(w ^ p_cw)
                                                | zero_bytes(w ^ p_cw2) | zero_bytes(w ^ p_pw);
                                for (; m != 0; m &= m - 1) handle(q + std::uint64_t(std::countr_zero(m)) / 8);
                        }
                        for (; q < end; ++q) { und += cells[q] == UNKNOWN || cells[q] == CHANGED; handle(q); }
                        undecided_now.fetch_add(und, std::memory_order_relaxed);
                        wins_now.fetch_add(wins_written, std::memory_order_relaxed);
                });
                undecided[col] = undecided_now.load();
                wins_into[opp] = wins_now.load();
                if (trace)
                        std::cout << "rtb ply " << ply << " colour " << col << (fwd ? " forward" : " retro") << (mark ? " mark" : "")
                                  << " U " << undecided[col] << " F " << F << " wins_out " << wins_into[opp] << " base " << base << " " << seconds_since(ts) << " s" << std::endl;
        }
        double const t_sweeps = seconds_since(t1);

        // the merge: a cell's value from the cells (the last window), or for WON and LOST from the one snapshot that has it
        auto const t3 = std::chrono::steady_clock::now();
        std::atomic<std::uint64_t> left{ 0 };
        for (int col = 0; col < 2; ++col)
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::uint64_t const b0 = std::uint64_t(col) * P;
                        std::array<std::uint16_t, block_size> old{};            // the values from the snapshots
                        bool any_old = false;
                        for (auto const& sn : snaps) {
                                auto const& z = sn.chunk[std::size_t(col) * NB + lo / block_size];
                                if (z.empty()) continue;
                                std::array<std::uint8_t, block_size> stage{};
                                std::size_t const r = zdecompress(stage.data(), hi - lo, z.data(), z.size());
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                for (std::uint64_t j = 0; j < hi - lo; ++j) {
                                        std::uint8_t const c = stage[j];
                                        if (Z.won(c)) old[j] = win(Z.win_depth(c) + sn.base);
                                        else if (Z.lost(c)) old[j] = loss(Z.loss_depth(c) + sn.base);
                                }
                                any_old = true;
                        }
                        for (std::uint64_t q = b0 + lo; q < b0 + hi; ++q) {
                                std::uint8_t const c = table[q];
                                std::uint16_t v = 0;
                                if (c == WON || c == LOST) {
                                        v = any_old ? old[q - b0 - lo] : 0;
                                        if (v == 0) left.fetch_add(1, std::memory_order_relaxed);
                                } else if (c == EXIT_WIN || c == WIN_LATER || c == LOSS_LATER) left.fetch_add(1, std::memory_order_relaxed);
                                else if (Z.won(c)) v = win(Z.win_depth(c) + base);
                                else if (Z.lost(c)) v = loss(Z.loss_depth(c) + base);
                                if (v != 0) sink.put(col, q % P, pos(q), v);
                        }
                });
        if (left.load() != 0) { std::cerr << "rtb: " << left.load() << " decided positions without a value (never reached, or lost by a reduction)" << std::endl; std::abort(); }
        g_stats.rounds += seconds_since(t1);
        std::cout << "rtb steps: sweeps " << t_sweeps << " s (" << ply << " plies, " << forward_sweeps << " forward, " << snaps.size()
                  << " reductions " << t_reduce << " s), output " << seconds_since(t3) << " s, snapshot " << snap_bytes.load() << " bytes" << std::endl;
}

// ---------------------------------------------------------------- one group: the generic engine (synthesis 7.9)
//
// rtbgen's sweeps (solve_group_rtb above is its first form, kept as the reference) over a cell store of any width,
// with the codes laid out by a codec, for every target:
//   ordered, depths    dtm, dtz, dtc: a sweep per ply and colour, the depths as offsets in a sliding window, the
//                      reductions moving the depths below the window into snapshots. A narrow cell is a short window:
//                      with 4 bits (5 win and 5 loss codes) a reduction every other ply, the snapshots being the log
//                      of the plies (wdlz's per-ply logs are this, with a window of two generations)
//   unordered, wdl     no ply order: one fresh win code and one fresh loss code, handled whenever met and then WON or
//                      LOST; a check counts every win. 8 codes: 3 bits (wdl3's states)
// Exits with depths (parity or not: dtm, and dtc or dtm on groups finer than the material) add EXIT_WIN (a provisional
// win through an exit, its depth in a 16-bit snapshot), WIN_LATER and LOSS_LATER (beyond the window). Every sweep
// chooses its direction (retrograde: only candidates are checked; forward: every undecided cell).
namespace eng {
constexpr std::uint8_t NONE = 0xff;                             // a code this layout does not have (wider than any cell)
struct Codec {
        int bits;
        bool parity;
        std::uint8_t WIN_LATER = NONE, WON, EXIT_WIN = NONE, WIN1, MATE, CAPT_DRAW, EXIT_DRAW, LOST, CHANGED, UNKNOWN, LOSS_LATER = NONE;
        int nwin, nloss, max_win, max_loss;                     // codes; plies (offsets from the base)
        // 8 bits, or exits with depths: rtbgenp's layout (ILLEGAL, CAPT_WIN, PAWN_WIN, WIN_IN_ONE .., .. MATE,
        // CAPT_DRAW, PAWN_DRAW, CAPT_CLOSS, CHANGED, UNKNOWN, BROKEN), its PAWN_ codes our EXIT_ ones; else compact
        // (WON, wins, losses, CAPT_DRAW, EXIT_DRAW, LOST, CHANGED, UNKNOWN)
        Codec(int b, bool par, bool exit_depths) : bits(b), parity(par)
        {
                int const N = 1 << b;
                bool const full = exit_depths || b == 8;
                int lo = 0, hi = N - 1;
                if (full) { WIN_LATER = std::uint8_t(lo++); }
                WON = std::uint8_t(lo++);
                if (full) { EXIT_WIN = std::uint8_t(lo++); LOSS_LATER = std::uint8_t(hi--); }
                UNKNOWN = std::uint8_t(hi--); CHANGED = std::uint8_t(hi--); LOST = std::uint8_t(hi--);
                EXIT_DRAW = std::uint8_t(hi--); CAPT_DRAW = std::uint8_t(hi--);
                WIN1 = std::uint8_t(lo); MATE = std::uint8_t(hi);
                int const free = hi - lo + 1;
                nwin = free / 2; nloss = free - nwin;
                max_win = par ? 2 * (nwin - 1) + WP : nwin;
                max_loss = par ? 2 * (nloss - 1) + LP : nloss - 1;
        }
        // parity: a win at the plies WIN_PARITY mod 2, a loss at the others (standard: wins odd from 1, losses even from
        // 0; giveaway: wins even from 0, losses odd from 1); without parity a win from 1 and a loss from 0
        static constexpr int WP = WIN_PARITY, LP = 1 - WIN_PARITY;
        bool won(std::uint8_t c) const { return c >= WIN1 && c < WIN1 + nwin; }
        bool lost(std::uint8_t c) const { return c <= MATE && c > MATE - nloss; }
        int min_win() const { return parity ? WP : 1; }
        int win_depth(std::uint8_t c) const { return parity ? 2 * (c - WIN1) + WP : c - WIN1 + 1; }
        int loss_depth(std::uint8_t c) const { return parity ? 2 * (MATE - c) + LP : MATE - c; }
        std::uint8_t win_code(int d) const { return std::uint8_t(parity ? WIN1 + (d - WP) / 2 : WIN1 + d - 1); }
        std::uint8_t loss_code(int d) const { return std::uint8_t(parity ? MATE - (d - LP) / 2 : MATE - d); }
};

// The cell stores. A store owns the cells of a group; the engine reads them through views, one per side to move: a
// view's cell q is position q of that side (table[stm] in solve_group_engine). A view: [] or get (any thread),
// put (the block's owner: no other thread writes its cells in that phase), cas (a predecessor's write), scan (the
// cells of a block holding one of 8 codes: handle(q); und: its UNKNOWN and CHANGED cells counted), same_cells (two
// views of the same cells: a material that is its own colour mirror, solved in one table)
//
// Byte cells: one vector, a view a span over its cells; or tables lent by the bytes sink (its planes, the material's
// final bytes: the output then finalises each cell in place, and the build holds one byte per position and side)
struct Bytes {
        static constexpr int bits = 8;
        std::uint64_t P;
        std::vector<std::uint8_t> t;
        std::array<std::uint8_t*, 2> lent{};
        Bytes(std::uint64_t p, std::uint8_t init, int tables = 2) : P(p), t(std::uint64_t(tables) * p, init) {}
        Bytes(std::uint64_t p, std::uint8_t init, std::array<std::uint8_t*, 2> planes, int tables) : P(p), lent(planes)
        {
                for (int k = 0; k < tables; ++k) std::fill(std::execution::par_unseq, planes[std::size_t(k)], planes[std::size_t(k)] + p, init);
        }
        std::size_t bytes() const { return lent[0] ? std::size_t(P) * (lent[1] ? 2 : 1) : t.size(); }
        struct View {
                std::span<std::uint8_t> s;
                std::uint8_t get(std::uint64_t q) const { return std::atomic_ref<std::uint8_t>(s[q]).load(std::memory_order_relaxed); }
                std::uint8_t operator[](std::uint64_t q) const { return get(q); }
                void put(std::uint64_t q, std::uint8_t c) const { s[q] = c; }
                bool cas(std::uint64_t q, std::uint8_t& from, std::uint8_t to) const { return std::atomic_ref<std::uint8_t>(s[q]).compare_exchange_weak(from, to, std::memory_order_relaxed); }
                bool same_cells(View const& o) const { return s.data() == o.s.data(); }
                template<class F> void scan(std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle) const
                {
                        constexpr std::uint64_t ones = 0x0101010101010101ull, low7 = 0x7f7f7f7f7f7f7f7full;
                        auto const zero = [](std::uint64_t x) { return ~(((x & low7) + low7) | x | low7); };
                        std::uint64_t pat[8];
                        for (std::size_t k = 0; k < 8; ++k) pat[k] = ones * codes[k];
                        std::uint64_t const pu = ones * cu, pc = ones * cc;
                        std::uint8_t const* const cells = s.data();
                        auto const one = [&](std::uint64_t q) {
                                std::uint8_t const c = cells[q];
                                und += c == cu || c == cc;
                                for (std::uint8_t k : codes) if (c == k) { handle(q); return; }
                        };
                        std::uint64_t q = lo;
                        for (; q < hi && q % 8 != 0; ++q) one(q);
                        for (; q + 8 <= hi; q += 8) {
                                std::uint64_t w;
                                std::memcpy(&w, cells + q, 8);
                                und += std::uint64_t(std::popcount(zero(w ^ pu) | zero(w ^ pc)));
                                std::uint64_t m = 0;
                                for (std::size_t k = 0; k < 8; ++k) m |= zero(w ^ pat[k]);
                                for (; m != 0; m &= m - 1) handle(q + std::uint64_t(std::countr_zero(m)) / 8);
                        }
                        for (; q < hi; ++q) one(q);
                }
        };
        View table(int k)
        {
                if (lent[0]) return { std::span<std::uint8_t>(lent[std::size_t(k)], P) };
                return { std::span<std::uint8_t>(t).subspan(std::uint64_t(k) * P, P) };
        }
};

// a view of a store of 4- or 3-bit cells (they cannot be a span): the store and the side's first cell
template<class Store>
struct BitsView {
        Store* s;
        int side;
        std::uint64_t b0;
        std::uint8_t get(std::uint64_t q) const { return s->get(b0 + q); }
        std::uint8_t operator[](std::uint64_t q) const { return get(q); }
        void put(std::uint64_t q, std::uint8_t c) const { s->put(b0 + q, c); }
        bool cas(std::uint64_t q, std::uint8_t& from, std::uint8_t to) const { return s->cas(b0 + q, from, to); }
        bool same_cells(BitsView const& o) const { return s == o.s && side == o.side; }
        template<class F> void scan(std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle) const
        {
                s->scan(side, lo, hi, codes, cu, cc, und, [&](std::uint64_t id) { handle(id - b0); });
        }
};

// two cells per byte, the colours apart (cell i of colour c in byte c * Pb + i / 2): a block of a sweep owns its
// bytes (block bounds are multiples of 16 cells), so put is a plain write; cas swaps the byte
struct Nibbles {
        static constexpr int bits = 4;
        std::uint64_t P, Pb;
        std::vector<std::uint8_t> t;
        Nibbles(std::uint64_t p, std::uint8_t init, int = 2) : P(p), Pb((p + 1) / 2), t(2 * ((p + 1) / 2) + 8, std::uint8_t(init * 0x11)) {}
        std::size_t bytes() const { return t.size(); }
        using View = BitsView<Nibbles>;
        View table(int k) { return { this, k, std::uint64_t(k) * P }; }
        std::uint64_t at(std::uint64_t id) const { return (id / P) * Pb + (id % P) / 2; }
        int shift(std::uint64_t id) const { return int(4 * ((id % P) & 1)); }
        std::uint8_t get(std::uint64_t id) const
        {
                return std::uint8_t(std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(t[at(id)])).load(std::memory_order_relaxed) >> shift(id) & 15);
        }
        void put(std::uint64_t id, std::uint8_t c)
        {
                std::uint8_t& b = t[at(id)];
                int const sh = shift(id);
                b = std::uint8_t((b & ~(15 << sh)) | c << sh);
        }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to)
        {
                std::atomic_ref<std::uint8_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint8_t b = a.load(std::memory_order_relaxed);
                for (;;) {
                        std::uint8_t const n = std::uint8_t(b >> sh & 15);
                        if (n != from) { from = n; return false; }
                        if (a.compare_exchange_weak(b, std::uint8_t((b & ~(15 << sh)) | to << sh), std::memory_order_relaxed)) return true;
                }
        }
        template<class F> void scan(int col, std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle)
        {
                constexpr std::uint64_t ones = 0x1111111111111111ull, low3 = 0x7777777777777777ull;
                auto const zero = [](std::uint64_t x) { return ~(((x & low3) + low3) | x | low3); };
                std::uint64_t pat[8];
                for (std::size_t k = 0; k < 8; ++k) pat[k] = ones * codes[k];
                std::uint64_t const pu = ones * cu, pc = ones * cc, b0 = std::uint64_t(col) * P;
                std::uint8_t const* const base = t.data() + std::uint64_t(col) * Pb;
                auto const one = [&](std::uint64_t q) {
                        std::uint8_t const c = get(q);
                        und += c == cu || c == cc;
                        for (std::uint8_t k : codes) if (c == k) { handle(q); return; }
                };
                std::uint64_t i = lo;
                for (; i < hi && i % 16 != 0; ++i) one(b0 + i);
                for (; i + 16 <= hi; i += 16) {
                        std::uint64_t w;
                        std::memcpy(&w, base + i / 2, 8);
                        und += std::uint64_t(std::popcount(zero(w ^ pu) | zero(w ^ pc)));
                        std::uint64_t m = 0;
                        for (std::size_t k = 0; k < 8; ++k) m |= zero(w ^ pat[k]);
                        for (; m != 0; m &= m - 1) handle(b0 + i + std::uint64_t(std::countr_zero(m)) / 4);
                }
                for (; i < hi; ++i) one(b0 + i);
        }
};

// 21 cells of 3 bits per 64-bit word, the colours apart (cell i of colour c in word c * Pw + i / 21). A block of a
// sweep is not a whole number of words, so the owner's write is an atomic xor of the bits that change (it knows the
// old code: nobody else writes its colour); cas swaps the word
struct Bits3 {
        static constexpr int bits = 3;
        std::uint64_t P, Pw;
        std::vector<std::uint64_t> t;
        static constexpr std::uint64_t ones = 0x1249249249249249ull, low2 = 3 * ones, high = 4 * ones;
        Bits3(std::uint64_t p, std::uint8_t init, int = 2) : P(p), Pw((p + 20) / 21), t(2 * ((p + 20) / 21) + 1, ones * init) {}
        std::size_t bytes() const { return 8 * t.size(); }
        using View = BitsView<Bits3>;
        View table(int k) { return { this, k, std::uint64_t(k) * P }; }
        std::uint64_t at(std::uint64_t id) const { return (id / P) * Pw + (id % P) / 21; }
        int shift(std::uint64_t id) const { return int(3 * ((id % P) % 21)); }
        std::uint8_t get(std::uint64_t id) const
        {
                return std::uint8_t(std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(t[at(id)])).load(std::memory_order_relaxed) >> shift(id) & 7);
        }
        void put(std::uint64_t id, std::uint8_t c)
        {
                std::atomic_ref<std::uint64_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint64_t const old = a.load(std::memory_order_relaxed) >> sh & 7;
                a.fetch_xor((old ^ c) << sh, std::memory_order_relaxed);
        }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to)
        {
                std::atomic_ref<std::uint64_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint64_t w = a.load(std::memory_order_relaxed);
                for (;;) {
                        std::uint8_t const n = std::uint8_t(w >> sh & 7);
                        if (n != from) { from = n; return false; }
                        if (a.compare_exchange_weak(w, (w & ~(std::uint64_t(7) << sh)) | std::uint64_t(to) << sh, std::memory_order_relaxed)) return true;
                }
        }
        template<class F> void scan(int col, std::uint64_t lo, std::uint64_t hi, std::array<std::uint8_t, 8> const& codes, std::uint8_t cu, std::uint8_t cc, std::uint64_t& und, F&& handle)
        {
                auto const zero = [](std::uint64_t x) { return ~(((x & low2) + low2) | x) & high; };     // the high bit of each zero field
                std::uint64_t pat[8];
                for (std::size_t k = 0; k < 8; ++k) pat[k] = ones * codes[k];
                std::uint64_t const pu = ones * cu, pc = ones * cc, b0 = std::uint64_t(col) * P;
                std::uint64_t const* const base = t.data() + std::uint64_t(col) * Pw;
                auto const one = [&](std::uint64_t q) {
                        std::uint8_t const c = get(q);
                        und += c == cu || c == cc;
                        for (std::uint8_t k : codes) if (c == k) { handle(q); return; }
                };
                std::uint64_t i = lo;
                for (; i < hi && i % 21 != 0; ++i) one(b0 + i);
                for (; i + 21 <= hi; i += 21) {
                        std::uint64_t const w = std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(base[i / 21])).load(std::memory_order_relaxed);
                        und += std::uint64_t(std::popcount(zero(w ^ pu) | zero(w ^ pc)));
                        std::uint64_t m = 0;
                        for (std::size_t k = 0; k < 8; ++k) m |= zero(w ^ pat[k]);
                        for (; m != 0; m &= m - 1) handle(b0 + i + std::uint64_t(std::countr_zero(m)) / 3);
                }
                for (; i < hi; ++i) one(b0 + i);
        }
};

struct Mode {
        int bits = 8;
        bool parity = false;            // dtm: wins odd, losses even (one code per two plies)
        bool exit_depths = false;       // an exit carries a depth (else every exit is a win, draw or loss in 1)
        bool ordered = true;            // the ply order (false: wdl only)
};
}
eng::Mode g_eng;                                                // the engine's mode, from the command line
bool g_engine = false;

template<class Cells, class ExecutionPolicy>
void solve_group_engine(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy, eng::Mode const M)
{
        using rtb::Dir;
        using rtb::wins_written;
        using rtb::wins_new;
        bool const par = M.parity, X = M.exit_depths, ord = M.ordered;
        eng::Codec Z(Cells::bits, par, X);
        if (ord && Z.nwin < (par ? 3 : 5)) { std::cerr << "engine: " << Cells::bits << " bits are too few for this target" << std::endl; std::abort(); }
        if (char const* e = std::getenv("EGDB_RTB_WINDOW"); e && *e) {   // a smaller window (plies), to test the reductions
                int const k = std::max(6, std::atoi(e));             // parity: the deepest of the class's parity up to k
                Z.max_win = std::min(Z.max_win, k - (par ? (k - Z.WP) % 2 : 0));
                Z.max_loss = std::min(Z.max_loss, k - (par ? (k - Z.LP) % 2 : 0));
        }
        std::uint8_t const WON = Z.WON, LOST = Z.LOST, WIN_LATER = Z.WIN_LATER, LOSS_LATER = Z.LOSS_LATER, EXIT_WIN = Z.EXIT_WIN,
                           EXIT_DRAW = Z.EXIT_DRAW, CAPT_DRAW = Z.CAPT_DRAW, CHANGED = Z.CHANGED, UNKNOWN = Z.UNKNOWN,
                           FRESH_WIN = Z.WIN1, FRESH_LOSS = Z.MATE;     // unordered: the two fresh codes
        int base = 0;
        int const wmin = Z.min_win();                                   // the fastest win (giveaway: 0, no move)
        auto const in_win = [&](int d) { return d - base >= wmin && d - base <= Z.max_win; };
        auto const in_loss = [&](int d) { return d >= base && d - base <= Z.max_loss; };
        auto const won = [&](std::uint8_t c) { return c == WON || Z.won(c); };
        auto const win_depth = [&](std::uint8_t c) { return c == WON ? 0 : Z.win_depth(c) + base; };
        auto const loss_depth = [&](std::uint8_t c) { return Z.loss_depth(c) + base; };
        auto const win_code = [&](int d) { return !ord ? FRESH_WIN : in_win(d) ? Z.win_code(d - base) : WIN_LATER; };
        auto const loss_code = [&](int d) { return !ord ? FRESH_LOSS : in_loss(d) ? Z.loss_code(d - base) : LOSS_LATER; };
        std::uint64_t const P = g.P, NB = num_blocks(P);
        // The tables: table[stm] is a view of the store's cells for the side to move stm (0 White, 1 Black). Cell q of
        // a table is position q with that side to move, and a sweep of one side reads and writes its own table and
        // marks in the other's. A one-sided material (dtm, the whole material one group, byte cells) is its own colour
        // mirror: with Black to move a position is its mirror image with White to move, so the store holds one table
        // and table[1] is a view of the cells of table[0]. A cell of such a table is then read as the Black-to-move
        // mirror image of its position (position()): its moves and unmoves lead to White-to-move positions, cells of
        // the same table at their own indices. The plies alternate as for two tables; where both views are the same
        // cells a depth is acted on once: White's sweep checks the candidates and acts on the losses of its depth,
        // Black's lets the wins of its depth mark candidates
        bool const sym = one_sided(g.mi->c) && g.all && par && ord && Cells::bits == 8 && dynamic_cast<ByteSink*>(&sink) != nullptr;
        ByteSink* const bytes_sink = dynamic_cast<ByteSink*>(&sink);
        std::array<std::uint8_t*, 2> lent{};
        if constexpr (std::is_same_v<Cells, eng::Bytes>) if (bytes_sink && ord) lent = bytes_sink->lend(g, sym ? 1 : 2);
        Cells store = [&]() -> Cells {
                if constexpr (std::is_same_v<Cells, eng::Bytes>) if (lent[0]) return Cells(P, UNKNOWN, lent, sym ? 1 : 2);
                return Cells(P, UNKNOWN, sym ? 1 : 2);
        }();
        struct Place { Pos p; std::uint64_t gp; };              // a position and its index in the group
        struct Table {
                typename Cells::View cells;
                Group const* g;
                int stm;                                        // the side to move whose sweep this view is
                int k;                                          // the table's own data (snapshots, counts): 0, or 1 for a second table
                bool both;                                      // the one table of a one-sided material
                std::uint8_t operator[](std::uint64_t q) const { return cells.get(q); }
                bool same_cells(Table const& o) const { return cells.same_cells(o.cells); }
                Pos at(std::uint64_t q) const { return g->pos(q, k); }             // the position cell q is stored for
                Place position(std::uint64_t q) const                               // the position whose moves and unmoves cell q takes
                {
                        if (!both) return { g->pos(q, stm), q };
                        Pos const p = mirror(g->pos(q, 0));
                        return { p, g->index(p) };
                }
        };
        std::array<Table, 2> const table{ Table{ store.table(0), &g, 0, 0, sym }, Table{ store.table(sym ? 0 : 1), &g, 1, sym ? 0 : 1, sym } };
        int const n_tables = table[0].same_cells(table[1]) ? 1 : 2;     // the tables with cells of their own
        std::vector<std::vector<char>> snapz[2];                // per table and block: the EXIT_WIN depths (16 bits), zstd
        std::vector<std::array<std::uint64_t, 4>> snap_mask[2]; // per table and block: their depths mod 256
        std::vector<std::uint8_t> snap_has[2];                  // per table: the depths mod 256 that occur
        std::atomic<std::uint64_t> snap_bytes{ 0 };
        // pass 0's wins by depth, for the sweeps' direction (an estimate: the depths beyond are left out). Its size: at most
        // HMAX, and no larger than the group (64 at least): zeroing 64 KB was most of a small group's time
        constexpr std::uint64_t HMAX = 4096;
        int const hmax = int(std::clamp<std::uint64_t>(P, 64, HMAX));
        std::vector<std::uint64_t> hist[2] = { std::vector<std::uint64_t>(std::size_t(hmax)), std::vector<std::uint64_t>(std::size_t(hmax)) };
        std::atomic<int> max_depth{ 0 };
        auto const note_depth = [&](int d) {
                int cur = max_depth.load(std::memory_order_relaxed);
                while (d > cur && !max_depth.compare_exchange_weak(cur, d, std::memory_order_relaxed)) {}
        };
        std::array<bool, 256> weaker{};                         // the codes any win replaces
        for (std::uint8_t c : { UNKNOWN, CHANGED, EXIT_DRAW, EXIT_WIN }) if (c != eng::NONE) weaker[c] = true;
        bool const faster = ord && !par;        // no parity: a sweep marks wins of two depths, the faster replaces the slower
        auto const set_win_value = [&](Table const& t, std::uint64_t q, std::uint8_t v) {
                std::uint8_t c = t[q];
                while (weaker[c] || (faster && c > v && Z.won(c)))
                        if (t.cells.cas(q, c, v)) { ++wins_written; wins_new += c != EXIT_WIN && !Z.won(c); return; }
        };
        auto const set_changed = [&](Table const& t, std::uint64_t q) {
                std::uint8_t c = t[q];
                while (c == UNKNOWN) if (t.cells.cas(q, c, CHANGED)) return;
        };
        auto const retro = [&](Place const& w, auto&& f) {      // f: the cells of its predecessors, in the other side's table
                for_each_inside_predecessor(g, w.p, w.gp, f);
        };
        auto const mark_wins = [&](Table const& into, Place const& w, int e) {  // a loss in e: its predecessors won in e + 1
                std::uint8_t v = FRESH_WIN;
                if (ord) {
                        note_depth(e + 1);
                        v = win_code(e + 1);
                        if (v == WIN_LATER) { std::cerr << "engine: a win in " << e + 1 << " beyond the window" << std::endl; std::abort(); }
                }
                retro(w, [&](std::uint64_t u) { set_win_value(into, u, v); });
        };
        // an exit's value for the side moving: unordered as wdl only (win, draw or loss in 1)
        auto const exit_value = [&](Pos const& p, MoveRef const& m) -> std::uint16_t {
                if (ord) return move_value(p, to_move(p, m));
                std::uint8_t const r = next_wdl(p, to_move(p, m));
                return r == WDL_LOSS ? win(1) : r == WDL_DRAW ? std::uint16_t(0) : loss(1);
        };
        auto const exits_value = [&](Pos const& p) -> std::uint16_t {
                int wn = INF, l = 0;
                bool drawn = false;
                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        if (inside_ref(m)) return true;
                        std::uint16_t const x = exit_value(p, m);
                        if (is_win(x)) wn = std::min(wn, plies(x));
                        else if (is_loss(x)) l = std::max(l, plies(x));
                        else drawn = true;
                        return true;
                });
                return wn < INF ? win_value(wn) : drawn ? std::uint16_t(0) : loss(l);
        };

        // the log: a line per pass, written as the pass ends. pass 0 per side to move (its captures), then a sweep per
        // ply: the positions it scanned, the losses of the side to move it found and the wins of the other side it
        // marked (each position counted once, when it is first known to be won or lost), its direction (F forward,
        // R retrograde) and the depths it decides. Every sweep is shown, those that decide nothing too; the last ones,
        // beyond the deepest value, only close the solve (plies N/A)
        // the pass log and the engine's summary line of a group of at least 2^16 positions: the small groups of the fine
        // granularities (118,587 one-position groups in 06-03-03-03-03 by configuration) would spend most of their time on
        // their lines (19 a group); the material's own lines sum them up
        bool const logged = P >= (std::uint64_t(1) << 16);
        rtb::PassLog plog(n_tables, logged);
        // pass 0, table by table (its blocks are the blocks of the sweeps, for the snapshot)
        auto const t0 = std::chrono::steady_clock::now();
        for (int stm = 0; stm < n_tables; ++stm) {
                Table const& t = table[std::size_t(stm)];
                auto const& cells = t.cells;
                int const col = t.k;
                auto const tp = std::chrono::steady_clock::now();
                std::atomic<std::uint64_t> p0_loss{ 0 }, p0_win{ 0 }, p0_draw{ 0 };
                snapz[col].resize(NB);
                snap_mask[col].assign(NB, {});
                snap_has[col].assign(256, 0);
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        int md = 0;
                        std::uint64_t n_loss = 0, n_win = 0, n_draw = 0;
                        std::uint64_t const lo0 = lo;
                        std::vector<std::uint16_t> sdepth;
                        std::array<std::uint64_t, 8> wins_at{};         // this block's wins of depths below 8, the rest singly
                        for (std::uint64_t id = lo; id < hi; ++id) {
                                Pos const p = t.at(id);
                                bool any = false, in = false, drawn = false;
                                int wn = INF, l = 0;
                                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                                        any = true;
                                        if (inside_ref(m)) { in = true; return true; }
                                        std::uint16_t const x = exit_value(p, m);
                                        if (is_win(x)) wn = std::min(wn, plies(x));
                                        else if (is_loss(x)) l = std::max(l, plies(x));
                                        else drawn = true;
                                        return true;
                                });
                                if (!any) {                                     // no move: the objective's end of the game
                                        if (GIVEAWAY) { cells.put(id, win_code(0)); ++n_win; ++wins_at[0]; }
                                        else { cells.put(id, loss_code(0)); ++n_loss; }
                                        continue;
                                }
                                if (wn < INF) {
                                        md = std::max(md, wn);
                                        if (wn < 8) ++wins_at[std::size_t(wn)];
                                        else if (wn < hmax) std::atomic_ref<std::uint64_t>(hist[col][std::size_t(wn)]).fetch_add(1, std::memory_order_relaxed);
                                        ++n_win;                                                         // (an EXIT_WIN is won: its depth may still shrink)
                                        if (!in || !X) { cells.put(id, win_code(wn)); continue; }      // decided
                                        cells.put(id, EXIT_WIN);                                     // provisional
                                        if (sdepth.empty()) sdepth.assign(hi - lo, 0);
                                        sdepth[id - lo] = std::uint16_t(wn);
                                        snap_mask[col][lo0 / block_size][std::size_t(wn % 256) / 64] |= std::uint64_t(1) << (wn % 64);
                                        std::atomic_ref<std::uint8_t>(snap_has[col][std::size_t(wn % 256)]).store(1, std::memory_order_relaxed);
                                        continue;
                                }
                                if (!in) {
                                        if (drawn) { cells.put(id, CAPT_DRAW); ++n_draw; }
                                        else { cells.put(id, loss_code(l)); ++n_loss; md = std::max(md, l + 1); }
                                        continue;
                                }
                                if (drawn) cells.put(id, EXIT_DRAW);     // else UNKNOWN: its exits (if any) all lose
                        }
                        note_depth(md);
                        p0_loss += n_loss; p0_win += n_win; p0_draw += n_draw;
                        for (std::size_t d = 0; d < 8; ++d)
                                if (wins_at[d] != 0) std::atomic_ref<std::uint64_t>(hist[col][d]).fetch_add(wins_at[d], std::memory_order_relaxed);
                        if (!sdepth.empty()) {
                                auto& z = snapz[col][lo0 / block_size];
                                char buf[ZSTD_COMPRESSBOUND(2 * block_size)];           // exact size: no spare capacity kept
                                z.assign(buf, buf + zcompress(buf, sizeof buf, sdepth.data(), sdepth.size() * 2, 1));
                                snap_bytes.fetch_add(z.size(), std::memory_order_relaxed);
                        }
                });
                plog.pass0(t.stm, P, p0_loss, p0_win, p0_draw, seconds_since(tp));
        }
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();

        // rtbgen's check_loss: every move inside to an opened win. Ordered: the depth from the slowest of them and of the
        // exits; in time (e <= ply) it marks its wins at once, a deeper loss waits for its ply. Unordered: LOST at once
        auto const check_loss = [&](Table const& own, Table const& other, std::uint64_t q, int ply) -> bool {
                auto const& cells = own.cells;
                Place const w = own.position(q);
                Pos const& p = w.p;
                std::uint64_t const gp = w.gp;
                int worst = 0;
                bool const all = for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        if (!inside_ref(m)) return true;
                        std::uint8_t const c = other[successor_index(g, p, gp, m)];
                        if (!ord) return c == WON || c == FRESH_WIN;
                        if (!won(c) || win_depth(c) > ply - 1) return false;
                        worst = std::max(worst, win_depth(c));
                        return true;
                });
                if (!all) {
                        // the same cells: another thread may have marked this cell won meanwhile (a move of it leads to a loss)
                        if (own.same_cells(other)) { for (std::uint8_t c = CHANGED; c == CHANGED && !cells.cas(q, c, UNKNOWN);) {} }
                        else cells.put(q, UNKNOWN);
                        return false;
                }
                if (!ord) { cells.put(q, LOST); mark_wins(other, w, 0); return true; }
                int e = worst + 1;
                if (X)
                        for_each_move(pad_pos(p), [&](MoveRef const& m) {      // the exits all lose (else pass 0 wrote a win or EXIT_DRAW)
                                if (!inside_ref(m)) e = std::max(e, plies(move_value(p, to_move(p, m))));
                                return true;
                        });
                cells.put(q, loss_code(e));
                if (e <= ply) mark_wins(other, w, e);
                else note_depth(e + 1);
                return true;
        };

        // the reductions: a new base behind the ply; the depths below it go to a snapshot (their codes, zstd per block)
        // and become WON or LOST; the others are re-encoded; the LATER ones are re-evaluated from their exits
        // A snapshot's chunks go to a scratch file (in EGDB_SCRATCH, else the store; PositionalFile::scratch, so it
        // disappears with the process), only their places stay in memory: the memory does not grow with the number of
        // reductions
        struct Chunk { std::uint64_t off = 0; std::uint32_t len = 0; };
        struct Snapshot { int base; std::vector<Chunk> chunk; };
        std::vector<Snapshot> snaps;
        PositionalFile snap;
        std::atomic<std::uint64_t> snap_end{ 0 };
        double t_reduce = 0;
        auto const reduce = [&](int nb) {
                auto const tr = std::chrono::steady_clock::now();
                Snapshot sn{ base, std::vector<Chunk>(2 * NB) };
                if (!snap) {
                        auto f = PositionalFile::scratch(std::getenv("EGDB_SCRATCH") ? std::string(std::getenv("EGDB_SCRATCH")) : g_dir, "snapshots");
                        if (!f) { std::cerr << f.error() << std::endl; std::exit(1); }
                        snap = std::move(*f);
                }
                int const old = base;
                eng::Codec const Zc = Z;
                for (int stm = 0; stm < n_tables; ++stm)
                        for_blocks(policy, P, [&, stm](std::uint64_t lo, std::uint64_t hi) {
                                Table const& t = table[std::size_t(stm)];
                                auto const& cells = t.cells;
                                int const col = t.k;
                                std::array<std::uint8_t, block_size> stage{};
                                bool any = false;
                                for (std::uint64_t q = lo; q < hi; ++q) {
                                        std::uint8_t const c = cells.get(q);
                                        if (Zc.won(c)) {
                                                int const d = Zc.win_depth(c) + old;
                                                if (d <= nb) { stage[q - lo] = std::uint8_t(c + 1); any = true; cells.put(q, WON); }
                                                else if (nb != old) cells.put(q, Zc.win_code(d - nb));
                                        } else if (Zc.lost(c)) {
                                                int const d = Zc.loss_depth(c) + old;
                                                if (d < nb) { stage[q - lo] = std::uint8_t(c + 1); any = true; cells.put(q, LOST); }
                                                else if (nb != old) cells.put(q, Zc.loss_code(d - nb));
                                        } else if (X && (c == WIN_LATER || c == LOSS_LATER)) {
                                                std::uint16_t const v = exits_value(t.at(q));
                                                int const d = plies(v);
                                                bool const fits = is_win(v) ? d - nb >= Zc.min_win() && d - nb <= Zc.max_win : d >= nb && d - nb <= Zc.max_loss;
                                                if (fits) cells.put(q, is_win(v) ? Zc.win_code(d - nb) : Zc.loss_code(d - nb));
                                        }
                                }
                                if (!any) return;
                                auto& z = sn.chunk[std::size_t(col) * NB + lo / block_size];
                                char buf[ZSTD_COMPRESSBOUND(block_size)];
                                z.len = std::uint32_t(zcompress(buf, sizeof buf, stage.data(), hi - lo, 1));
                                z.off = snap_end.fetch_add(z.len, std::memory_order_relaxed);
                                if (!snap.write_at(buf, z.len, z.off)) { std::cerr << "snapshot: write failed (scratch space?)" << std::endl; std::exit(1); }
                                snap_bytes.fetch_add(z.len, std::memory_order_relaxed);
                        });
                base = nb;
                snaps.push_back(std::move(sn));
                t_reduce += seconds_since(tr);
        };

        // the sweeps (the direction choice as solve_group_rtb's)
        static int const dir_mode = [] {
                std::string const e = std::getenv("EGDB_RTB_DIR") ? std::getenv("EGDB_RTB_DIR") : "auto";
                return e == "retro" ? 0 : e == "forward" ? 1 : 2;
        }();
        static double const alpha = std::getenv("EGDB_RTB_ALPHA") ? std::atof(std::getenv("EGDB_RTB_ALPHA")) : 2.0;
        Dir dir_next[2] = { dir_mode == 1 ? Dir::forward : Dir::retro, dir_mode == 1 ? Dir::forward : Dir::retro };
        std::uint64_t undecided[2] = { P, P };
        std::uint64_t wins_into[2] = { 0, 0 };
        int forward_sweeps = 0, ply = 0, idle = 0, n_closing = 0;
        // the sweep of one side at a ply: its own table, and the other side's, which its moves and unmoves lead into
        auto const sweep = [&](Table const& own, Table const& other, int const ply) {
                auto const& cells = own.cells;
                bool const shared = own.same_cells(other);      // both views the same cells: a depth is acted on once
                int const col = own.k, opp = other.k;           // the tables' own data
                bool const loss_phase = !shared || own.stm == 0, win_phase = !shared || own.stm == 1;
                // this sweep's own losses and wins: parity one depth each, else both p - 1 and p; unordered the fresh codes.
                // Parity: White (the even plies) acts on its losses of depth p and Black on its wins of depth p (standard;
                // giveaway, its wins in 0 first: the other way round), so a loss in d of one side marks the other's wins
                // in d + 1 for its next sweep, and a win in d its loss candidates, checked in its next sweep for d + 1
                bool const own_loss_now = (own.stm == 0) == (WIN_PARITY == 1);
                int const de = own_loss_now ? ply : ply - 1, dw = own_loss_now ? ply - 1 : ply;
                int const de1 = par ? de : ply - 1, de2 = par ? de : ply, dw1 = par ? dw : ply - 1, dw2 = par ? dw : ply;
                auto const lcode = [&](int d) { return d >= 0 && in_loss(d) ? loss_code(d) : UNKNOWN; };
                auto const wcode = [&](int d) { return d >= wmin && in_win(d) ? win_code(d) : UNKNOWN; };
                std::uint8_t const cl = ord ? lcode(de1) : FRESH_LOSS, cl2 = ord ? lcode(de2) : FRESH_LOSS,
                                   cw = ord ? wcode(dw1) : FRESH_WIN, cw2 = ord ? wcode(dw2) : FRESH_WIN;
                bool const has_w = cw != UNKNOWN, has_w2 = cw2 != UNKNOWN;
                bool const has_w_any = !shared || has_w;       // (two tables: whatever the codes are)
                bool const read_snap = X && win_phase && ((has_w && snap_has[col][std::size_t(dw1 % 256)] != 0) || (has_w2 && snap_has[col][std::size_t(dw2 % 256)] != 0));
                Dir const dir = dir_next[col];
                std::uint64_t F = wins_into[col];
                if (!ord) F += ply < 2 ? hist[col][1] : 0;
                else F += (has_w && dw1 < hmax ? hist[col][std::size_t(dw1)] : 0) + (!par && has_w2 && dw2 < hmax ? hist[col][std::size_t(dw2)] : 0);
                if (dir_mode == 2 && win_phase) dir_next[opp] = double(undecided[opp]) < alpha * double(F) ? Dir::forward : Dir::retro;
                bool const mark = dir_next[opp] == Dir::retro;
                bool const fwd = loss_phase && dir == Dir::forward;
                forward_sweeps += fwd;
                std::atomic<std::uint64_t> undecided_now{ 0 }, wins_now{ 0 }, scanned_now{ 0 }, losses_now{ 0 }, new_wins_now{ 0 };
                std::atomic<bool> work{ false };
                auto const ts = std::chrono::steady_clock::now();
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::uint64_t n_scan = 0, n_loss = 0;
                        wins_new = 0;
                        std::uint16_t sbuf[block_size];
                        bool sb = false;
                        if (read_snap) {
                                auto const& mk = snap_mask[col][lo / block_size];
                                auto const has = [&](int d) { return d >= 1 && (mk[std::size_t(d % 256) / 64] >> (d % 64) & 1) != 0; };
                                if (has(dw1) || has(dw2)) {
                                        auto const& z = snapz[col][lo / block_size];
                                        std::size_t const r = zdecompress(sbuf, (hi - lo) * 2, z.data(), z.size());
                                        if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                        sb = true;
                                }
                        }
                        // the fresh wins are met when they mark candidates, turn WON (unordered) or may need a correction
                        // (exits with depths, no parity: an inside win in p written over an EXIT_WIN in p - 1)
                        bool const wins_met = mark || !ord || (sb && !par);
                        std::uint8_t const k_un = fwd ? UNKNOWN : CHANGED, k_pw = sb ? EXIT_WIN : CHANGED,
                                           k_cw = wins_met ? cw : CHANGED, k_cw2 = wins_met ? cw2 : CHANGED;
                        // the same cells: White's sweep meets the candidates and the losses, Black's the wins; a code that
                        // no cell acts on fills the rest
                        std::uint8_t const no = eng::NONE, s_cw = wins_met && has_w ? cw : no;
                        std::array<std::uint8_t, 8> const codes = !shared ? std::array<std::uint8_t, 8>{ CHANGED, k_un, cl, cl2, k_cw, k_cw2, k_pw, CHANGED }
                                                                : loss_phase ? std::array<std::uint8_t, 8>{ CHANGED, k_un, cl, cl2, CHANGED, CHANGED, CHANGED, CHANGED }
                                                                : std::array<std::uint8_t, 8>{ s_cw, s_cw, s_cw, s_cw, s_cw, s_cw, sb ? EXIT_WIN : s_cw, s_cw };
                        bool any = false;
                        auto const handle = [&](std::uint64_t q) {
                                std::uint8_t c = cells.get(q);
                                ++n_scan;
                                if (c == CHANGED) { if (loss_phase) { any = true; n_loss += check_loss(own, other, q, ply); } }
                                else if (c == UNKNOWN) { if (fwd && check_loss(own, other, q, ply)) { any = true; ++n_loss; } }
                                else if (loss_phase && (c == cl || c == cl2)) {
                                        any = true;
                                        if (!ord) cells.put(q, LOST);
                                        mark_wins(other, own.position(q), ord ? loss_depth(c) : 0);
                                } else if (win_phase && has_w_any && (c == cw || c == cw2)) {
                                        any = true;
                                        if (!ord) cells.put(q, WON);
                                        else if (sb && !par && has_w && c == cw2 && sbuf[q - lo] == dw1) cells.put(q, cw);
                                        if (mark) retro(own.position(q), [&](std::uint64_t u) { set_changed(other, u); });
                                } else if (win_phase && sb && c == EXIT_WIN) {
                                        int const d = sbuf[q - lo];
                                        if (d != dw1 && d != dw2) return;
                                        any = true;
                                        cells.put(q, d == dw1 ? cw : cw2);                      // final now
                                        if (mark) retro(own.position(q), [&](std::uint64_t u) { set_changed(other, u); });
                                }
                        };
                        wins_written = 0;
                        std::uint64_t und = 0;
                        cells.scan(lo, hi, codes, UNKNOWN, CHANGED, und, handle);
                        undecided_now.fetch_add(und, std::memory_order_relaxed);
                        wins_now.fetch_add(wins_written, std::memory_order_relaxed);
                        scanned_now.fetch_add(n_scan, std::memory_order_relaxed);
                        losses_now.fetch_add(n_loss, std::memory_order_relaxed);
                        new_wins_now.fetch_add(wins_new, std::memory_order_relaxed);
                        if (any) work.store(true, std::memory_order_relaxed);
                });
                undecided[col] = undecided_now.load();
                wins_into[opp] = wins_now.load();
                idle = work.load() ? 0 : idle + 1;
                // the depths this sweep decides: the side to move's losses in de, the other side's wins in de + 1 (without the
                // parity: in ply - 1 or ply, and ply or ply + 1); a sweep beyond the deepest value only closes the solve
                bool const closing = losses_now + new_wins_now == 0 && (!ord || (par ? de : ply - 1) > max_depth.load());
                n_closing = closing ? n_closing + 1 : 0;
                if (logged) {
                        std::string const plies = closing ? "N/A" : !ord ? "-" : par ? std::format("{}/{}", de, de + 1) : std::format("{}-{}/{}-{}", ply - 1, ply, ply, ply + 1);
                        plog.sweep(ply + 1, own.stm, fwd, plies, scanned_now, losses_now, new_wins_now, seconds_since(ts));
                }
        };
        // the driver: the plies in turn, the sweep of the side ply mod 2 (White's at the even plies), its moves and
        // unmoves leading into the other side's table
        for (;; ++ply) {
                if (ord ? ply > max_depth.load() + 2 : idle == 2) break;
                if (ord && (!in_win(ply + 1) || !in_loss(ply))) reduce(std::max(base, par ? (ply - 2) & ~1 : ply - 3));
                sweep(table[std::size_t(ply % 2)], table[std::size_t(1 - ply % 2)], ply);
        }
        double const t_sweeps = seconds_since(t1);
        plog.done(ply + 1, n_closing, ord ? max_depth.load() : -1, P * std::uint64_t(n_tables), seconds_since(t0));

        // the output: a cell's value from the cells (the last window), or for WON and LOST from the one snapshot that
        // has it. Unordered: no depths (placeholders until the wdl target writes wdl files only)
        auto const t3 = std::chrono::steady_clock::now();
        std::atomic<std::uint64_t> left{ 0 };
        for (int stm = 0; stm < n_tables; ++stm)
                for_blocks(policy, P, [&, stm](std::uint64_t lo, std::uint64_t hi) {
                        Table const& t = table[std::size_t(stm)];
                        int const col = t.k;
                        std::array<std::uint16_t, block_size> old{};
                        bool any_old = false;
                        for (auto const& sn : snaps) {
                                auto const& z = sn.chunk[std::size_t(col) * NB + lo / block_size];
                                if (z.len == 0) continue;
                                std::array<std::uint8_t, block_size> stage{};
                                char buf[ZSTD_COMPRESSBOUND(block_size)];
                                if (!snap.read_at(buf, z.len, z.off)) { std::cerr << "snapshot: read failed" << std::endl; std::exit(1); }
                                std::size_t const r = zdecompress(stage.data(), hi - lo, buf, z.len);
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                for (std::uint64_t j = 0; j < hi - lo; ++j) {
                                        if (stage[j] == 0) continue;
                                        std::uint8_t const c = std::uint8_t(stage[j] - 1);
                                        if (Z.won(c)) old[j] = win(Z.win_depth(c) + sn.base);
                                        else if (Z.lost(c)) old[j] = loss(Z.loss_depth(c) + sn.base);
                                }
                                any_old = true;
                        }
                        for (std::uint64_t q = lo; q < hi; ++q) {
                                std::uint8_t const c = t[q];
                                std::uint16_t v = 0;
                                if (!ord) {
                                        if (c == WON) v = win(1);
                                        else if (c == LOST) v = loss(2);
                                        else if (c == FRESH_WIN || c == FRESH_LOSS || c == CHANGED) left.fetch_add(1, std::memory_order_relaxed);
                                } else if (c == WON || c == LOST) {
                                        v = any_old ? old[q - lo] : 0;
                                        if (v == 0) left.fetch_add(1, std::memory_order_relaxed);
                                } else if (c == EXIT_WIN || c == WIN_LATER || c == LOSS_LATER || c == CHANGED) left.fetch_add(1, std::memory_order_relaxed);
                                else if (Z.won(c)) v = win(Z.win_depth(c) + base);
                                else if (Z.lost(c)) v = loss(Z.loss_depth(c) + base);
                                if (lent[0]) bytes_sink->put_slot(t.stm, q, v);       // in place: cell q is slot q (a draw too: its cell held a code)
                                else if (v != 0) sink.put(t.stm, q, t.at(q), v);
                        }
                });
        if (left.load() != 0) { std::cerr << "engine: " << left.load() << " positions left undecided or without a value" << std::endl; std::abort(); }
        g_stats.rounds += seconds_since(t1);
        if (logged)
                std::cout << "engine steps (" << Cells::bits << " bits, " << (n_tables == 1 ? "one table" : "two tables") << ", table " << thousands(store.bytes()) << " bytes): sweeps " << duration(t_sweeps) << " (" << ply << " sweeps, "
                          << forward_sweeps << " forward, " << snaps.size() << " reductions " << duration(t_reduce) << "), output " << duration(seconds_since(t3))
                          << ", snapshot " << thousands(snap_bytes.load()) << " bytes" << std::endl;
}

template<class ExecutionPolicy>
void solve_group_eng(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        if (g_eng.bits == 3) solve_group_engine<eng::Bits3>(g, sink, policy, g_eng);
        else if (g_eng.bits == 4) solve_group_engine<eng::Nibbles>(g, sink, policy, g_eng);
        else solve_group_engine<eng::Bytes>(g, sink, policy, g_eng);
}

// ---------------------------------------------------------------- one group, WDL only: rule tables and one loop
//
// Win, draw or loss without depths, so without a ply order: a value may be used as soon as it is written. A WDL loop
// is a state machine on the cell codes, given by a rule set of 256-entry tables (rtbgen's tbl, win_loss and loss_win,
// which rtbgen updates every ply, are such tables; without a ply order they stay fixed):
//   pass 0      the code of a position from its exits (as wdl: probe_wdl) and whether it has moves inside
//   act         a retrograde sweep's action on a cell of this code (rtbgen's tbl): mark the predecessors won (a fresh
//               loss), mark them as candidates (a fresh win), or check (a candidate); after: its code afterwards
//   counts_win  a successor that counts as won for the loss check (rtbgen's win_loss); counts_loss: as lost
//   on_loss     (retro) a predecessor's code when a successor is lost (rtbgen's loss_win and SET_WIN_VALUE); with
//               test_loss, only if it has no capture (a decided draw from pass 0 must not take it)
//   on_win      (retro) a predecessor's code when a successor is won: a candidate (CHANGED, the delayed check), or
//               EVALUATE: evaluated at once (no candidate state)
//   forward     the cells a forward pass evaluates (fwd), whether they can lose (lossable), a capture test first
//               (test_fwd), and their codes when a move inside reaches a loss (fwd_win) or all reach wins (fwd_loss)
// The rule sets:
//   wdl3        8 states: UNKNOWN, CHANGED, WIN_FRESH, WIN, LOSS_FRESH, LOSS, EXIT_DRAW (an exit draws: can still
//               win), CAPT_DRAW (decided draw). Retrograde sweeps alternating between the colours: a fresh loss marks
//               its predecessors WIN_FRESH, a fresh win marks them CHANGED, a candidate is checked once (a loss marks
//               its wins at once), until two sweeps in a row find nothing to do
//   wdl2        4 states: UNKNOWN, WIN, LOSS, ANY_DRAW (an exit draws or a decided draw, Chinook's at-least-a-draw).
//               Forward passes in place until one changes fewer than 1 in 32 positions; the changes of the next pass
//               are the queue (a list), processed in levels (a queued loss: UNKNOWN predecessors WIN, ANY_DRAW ones
//               after a capture test; a queued win: UNKNOWN predecessors evaluated at once)
// The exits are looked up as wdl only. For now the depth files written beside the wdl files hold a placeholder
// (win 1, loss 2): only the wdl files are results. A cell is a byte, or a nibble (EGDB_WDL_NIBBLES=1, the cell
// stores below).
namespace wdlx {
constexpr std::uint8_t EVALUATE = 0, WIN = 3, WIN_FRESH = 4, LOSS_FRESH = 0xf8, LOSS = 0xf9, CAPT_DRAW = 0xfa,
                       EXIT_DRAW = 0xfb, CHANGED = 0xfd, UNKNOWN = 0xfe;
constexpr std::uint8_t ANY_DRAW = EXIT_DRAW;                    // wdl2: both draws in one state
enum Act : std::uint8_t { NONE, MARK_WINS, MARK_CANDIDATES, CHECK };
enum class Mode { sweeps, forward_then_queue };
struct Rules {
        Mode mode;
        std::uint8_t no_moves, exit_win, exits_draw, exits_loss, inside_exit_draw, inside;      // pass 0
        std::uint8_t check_loss, check_fail;                    // the delayed check's outcomes
        std::array<Act, 256> act{};
        std::array<std::uint8_t, 256> after{}, on_loss{}, on_win{}, fwd_win{}, fwd_loss{};
        std::array<bool, 256> counts_win{}, counts_loss{}, test_loss{}, fwd{}, lossable{}, test_fwd{};
        Rules(Mode m) : mode(m) { for (int c = 0; c < 256; ++c) after[c] = on_loss[c] = on_win[c] = fwd_win[c] = fwd_loss[c] = std::uint8_t(c); }
};
inline Rules const& wdl3_rules()
{
        static Rules const r = [] {
                Rules r(Mode::sweeps);
                r.no_moves = LOSS_FRESH; r.exit_win = WIN_FRESH; r.exits_draw = CAPT_DRAW; r.exits_loss = LOSS_FRESH;
                r.inside_exit_draw = EXIT_DRAW; r.inside = UNKNOWN;
                r.check_loss = LOSS; r.check_fail = UNKNOWN;
                r.act[LOSS_FRESH] = MARK_WINS;       r.after[LOSS_FRESH] = LOSS;
                r.act[WIN_FRESH] = MARK_CANDIDATES;  r.after[WIN_FRESH] = WIN;
                r.act[CHANGED] = CHECK;
                for (std::uint8_t c : { UNKNOWN, CHANGED, EXIT_DRAW }) r.on_loss[c] = WIN_FRESH;
                r.on_win[UNKNOWN] = CHANGED;
                r.counts_win[WIN] = r.counts_win[WIN_FRESH] = true;
                r.counts_loss[LOSS] = r.counts_loss[LOSS_FRESH] = true;
                for (std::uint8_t c : { UNKNOWN, CHANGED, EXIT_DRAW }) { r.fwd[c] = true; r.fwd_win[c] = WIN_FRESH; }
                r.lossable[UNKNOWN] = r.lossable[CHANGED] = true;
                r.fwd_loss[UNKNOWN] = r.fwd_loss[CHANGED] = LOSS_FRESH;
                return r;
        }();
        return r;
}
inline Rules const& wdl2_rules()
{
        static Rules const r = [] {
                Rules r(Mode::forward_then_queue);
                r.no_moves = LOSS; r.exit_win = WIN; r.exits_draw = ANY_DRAW; r.exits_loss = LOSS;
                r.inside_exit_draw = ANY_DRAW; r.inside = UNKNOWN;
                r.check_loss = LOSS; r.check_fail = UNKNOWN;
                r.on_loss[UNKNOWN] = WIN;
                r.on_loss[ANY_DRAW] = WIN; r.test_loss[ANY_DRAW] = true;
                r.on_win[UNKNOWN] = EVALUATE;
                r.counts_win[WIN] = true;
                r.counts_loss[LOSS] = true;
                r.fwd[UNKNOWN] = r.fwd[ANY_DRAW] = true;
                r.lossable[UNKNOWN] = true;
                r.test_fwd[ANY_DRAW] = true;
                r.fwd_win[UNKNOWN] = r.fwd_win[ANY_DRAW] = WIN;
                r.fwd_loss[UNKNOWN] = LOSS;
                return r;
        }();
        return r;
}
}

// The cell stores of the WDL loops: a byte per cell, or a nibble per cell (two cells per byte, half the table). The
// rules keep their byte codes: a code's low nibble is distinct among the codes of wdl3 and wdl2, so a nibble stores
// c & 15 and reads back n < 8 ? n : 0xf0 | n. A colour's cells are stored apart (cell i of colour c in byte
// c * Pb + i / 2), so a block of the scans owns its bytes. Two cells share a byte, so every write is a compare-and-swap
// of the byte (a predecessor's write may meet the other nibble's at the same time).
namespace wdlx {
inline constexpr std::uint8_t nib_enc(std::uint8_t c) { return std::uint8_t(c & 15); }
inline constexpr std::uint8_t nib_dec(std::uint8_t n) { return n < 8 ? n : std::uint8_t(0xf0 | n); }
static_assert([] { for (std::uint8_t c : { WIN, WIN_FRESH, LOSS_FRESH, LOSS, CAPT_DRAW, EXIT_DRAW, CHANGED, UNKNOWN }) if (nib_dec(nib_enc(c)) != c) return false; return true; }());

struct ByteCells {
        static constexpr char const* name = "bytes";
        std::uint64_t P;
        std::vector<std::uint8_t> t;
        ByteCells(std::uint64_t p, std::uint8_t init) : P(p), t(2 * p, init) {}
        std::size_t bytes() const { return t.size(); }
        std::uint8_t get(std::uint64_t id) const { return std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(t[id])).load(std::memory_order_relaxed); }
        void set(std::uint64_t id, std::uint8_t c) { std::atomic_ref<std::uint8_t>(t[id]).store(c, std::memory_order_relaxed); }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to) {
                return std::atomic_ref<std::uint8_t>(t[id]).compare_exchange_weak(from, to, std::memory_order_relaxed);
        }
        // the cells of colour col in [lo, hi) whose code matches one of the patterns: handle(id), 8 cells per word
        template<class F> bool scan(int col, std::uint64_t lo, std::uint64_t hi, std::vector<std::uint8_t> const& codes, F&& handle) {
                constexpr std::uint64_t ones = 0x0101010101010101ull, low7 = 0x7f7f7f7f7f7f7f7full;
                auto const zero = [](std::uint64_t x) { return ~(((x & low7) + low7) | x | low7); };
                std::uint64_t pat[8]; std::size_t np = 0;
                for (std::uint8_t c : codes) pat[np++] = ones * c;
                std::uint8_t const* const cells = t.data();
                bool any = false;
                std::uint64_t q = std::uint64_t(col) * P + lo, end = std::uint64_t(col) * P + hi;
                for (; q < end && q % 8 != 0; ++q) any |= handle(q);
                for (; q + 8 <= end; q += 8) {
                        std::uint64_t w;
                        std::memcpy(&w, cells + q, 8);
                        std::uint64_t m = 0;
                        for (std::size_t k = 0; k < np; ++k) m |= zero(w ^ pat[k]);
                        for (; m != 0; m &= m - 1) any |= handle(q + std::uint64_t(std::countr_zero(m)) / 8);
                }
                for (; q < end; ++q) any |= handle(q);
                return any;
        }
};

struct NibbleCells {
        static constexpr char const* name = "nibbles";
        std::uint64_t P, Pb;
        std::vector<std::uint8_t> t;
        NibbleCells(std::uint64_t p, std::uint8_t init) : P(p), Pb((p + 1) / 2), t(2 * ((p + 1) / 2) + 8, std::uint8_t(nib_enc(init) * 0x11)) {}
        std::size_t bytes() const { return t.size(); }
        std::uint8_t* at(std::uint64_t id) { return &t[(id / P) * Pb + (id % P) / 2]; }
        std::uint8_t const* at(std::uint64_t id) const { return &t[(id / P) * Pb + (id % P) / 2]; }
        static int shift(std::uint64_t id, std::uint64_t P) { return int(4 * ((id % P) & 1)); }
        std::uint8_t get(std::uint64_t id) const {
                std::uint8_t const b = std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(*at(id))).load(std::memory_order_relaxed);
                return nib_dec(std::uint8_t(b >> shift(id, P) & 15));
        }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to) {
                std::atomic_ref<std::uint8_t> a(*at(id));
                int const sh = shift(id, P);
                std::uint8_t b = a.load(std::memory_order_relaxed);
                for (;;) {
                        std::uint8_t const n = std::uint8_t(b >> sh & 15);
                        if (n != nib_enc(from)) { from = nib_dec(n); return false; }
                        std::uint8_t const nb = std::uint8_t((b & ~(15 << sh)) | nib_enc(to) << sh);
                        if (a.compare_exchange_weak(b, nb, std::memory_order_relaxed)) return true;
                }
        }
        void set(std::uint64_t id, std::uint8_t c) {
                std::atomic_ref<std::uint8_t> a(*at(id));
                int const sh = shift(id, P);
                std::uint8_t b = a.load(std::memory_order_relaxed);
                while (!a.compare_exchange_weak(b, std::uint8_t((b & ~(15 << sh)) | nib_enc(c) << sh), std::memory_order_relaxed)) {}
        }
        // 16 cells per word (block bounds are multiples of 16, so a word never spans two blocks)
        template<class F> bool scan(int col, std::uint64_t lo, std::uint64_t hi, std::vector<std::uint8_t> const& codes, F&& handle) {
                constexpr std::uint64_t ones = 0x1111111111111111ull, low3 = 0x7777777777777777ull;
                auto const zero = [](std::uint64_t x) { return ~(((x & low3) + low3) | x | low3); };
                std::uint64_t pat[8]; std::size_t np = 0;
                for (std::uint8_t c : codes) pat[np++] = ones * nib_enc(c);
                std::uint64_t const b0 = std::uint64_t(col) * P;
                std::uint8_t const* const base = t.data() + std::uint64_t(col) * Pb;
                bool any = false;
                std::uint64_t i = lo;
                for (; i < hi && i % 16 != 0; ++i) any |= handle(b0 + i);
                for (; i + 16 <= hi; i += 16) {
                        std::uint64_t w;
                        std::memcpy(&w, base + i / 2, 8);
                        std::uint64_t m = 0;
                        for (std::size_t k = 0; k < np; ++k) m |= zero(w ^ pat[k]);
                        for (; m != 0; m &= m - 1) any |= handle(b0 + i + std::uint64_t(std::countr_zero(m)) / 4);
                }
                for (; i < hi; ++i) any |= handle(b0 + i);
                return any;
        }
};

// wdl2's four states in 2 bits, 4 cells per byte, the colours apart (cell i of colour c in byte c * Pb + i / 4).
// A block of a pass owns its bytes (block bounds are multiples of 4 cells) and only it writes its colour in pass 0
// and the forward passes, so set is a plain write; in the queue phase any thread may write any cell: cas swaps the byte
struct Bits2Cells {
        static constexpr char const* name = "2 bits";
        static constexpr std::uint8_t enc(std::uint8_t c) { return c == UNKNOWN ? 0 : c == ANY_DRAW ? 1 : c == LOSS ? 2 : 3; }
        static constexpr std::uint8_t dec(std::uint8_t n) { constexpr std::uint8_t d[4] = { UNKNOWN, ANY_DRAW, LOSS, WIN }; return d[n]; }
        std::uint64_t P, Pb;
        std::vector<std::uint8_t> t;
        Bits2Cells(std::uint64_t p, std::uint8_t init) : P(p), Pb((p + 3) / 4), t(2 * ((p + 3) / 4), std::uint8_t(0x55 * enc(init))) {}
        std::size_t bytes() const { return t.size(); }
        std::uint64_t at(std::uint64_t id) const { return (id / P) * Pb + (id % P) / 4; }
        int shift(std::uint64_t id) const { return int(2 * ((id % P) & 3)); }
        std::uint8_t get(std::uint64_t id) const
        {
                return dec(std::uint8_t(std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(t[at(id)])).load(std::memory_order_relaxed) >> shift(id) & 3));
        }
        bool cas(std::uint64_t id, std::uint8_t& from, std::uint8_t to)
        {
                std::atomic_ref<std::uint8_t> a(t[at(id)]);
                int const sh = shift(id);
                std::uint8_t w = a.load(std::memory_order_relaxed);
                for (;;) {
                        std::uint8_t const n = std::uint8_t(w >> sh & 3);
                        if (n != enc(from)) { from = dec(n); return false; }
                        if (a.compare_exchange_weak(w, std::uint8_t((w & ~(3 << sh)) | enc(to) << sh), std::memory_order_relaxed)) return true;
                }
        }
        void set(std::uint64_t id, std::uint8_t c)
        {
                std::uint8_t& b = t[at(id)];
                int const sh = shift(id);
                b = std::uint8_t((b & ~(3 << sh)) | enc(c) << sh);
        }
        template<class F> bool scan(int col, std::uint64_t lo, std::uint64_t hi, std::vector<std::uint8_t> const& codes, F&& handle)
        {
                bool any = false;                               // the sweeps mode needs more than four states: for completeness
                for (std::uint64_t q = std::uint64_t(col) * P + lo; q < std::uint64_t(col) * P + hi; ++q)
                        if (std::ranges::find(codes, get(q)) != codes.end()) any |= handle(q);
                return any;
        }
};
}
static_assert(block_size % 16 == 0);

template<class Cells, class ExecutionPolicy>
void solve_group_wdl_in(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        using namespace wdlx;
        Rules const& R = g_wdl == 3 ? wdl3_rules() : wdl2_rules();
        std::uint64_t const P = g.P, T = 2 * P;
        auto const pos = [&](std::uint64_t id) { return g.pos(id % P, int(id / P)); };
        Cells cells(P, R.inside);
        auto const ld = [&](std::uint64_t id) { return cells.get(id); };
        auto const retro = [&](std::uint64_t id, Pos const& p, auto&& f) {
                std::uint64_t const other = (1 - id / P) * P;
                for_each_inside_predecessor(g, p, id % P, [&](std::uint64_t i) { f(other + i); });
        };
        std::atomic<std::uint64_t> evals{ 0 }, captests{ 0 };

        // pass 0: the exits as wdl
        auto const t0 = std::chrono::steady_clock::now();
        for (int col = 0; col < 2; ++col)
                for_blocks(policy, P, [&](std::uint64_t lo0, std::uint64_t hi0) {
                        for (std::uint64_t id = std::uint64_t(col) * P + lo0; id < std::uint64_t(col) * P + hi0; ++id) {
                                Pos const p = pos(id);
                                bool any = false, in = false, drawn = false, wins = false;
                                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                                        any = true;
                                        if (inside_ref(m)) { in = true; return true; }
                                        std::uint8_t const r = next_wdl(p, to_move(p, m));     // the child's, for its side to move
                                        if (r == WDL_LOSS) wins = true;
                                        else if (r == WDL_DRAW) drawn = true;
                                        return true;
                                });
                                cells.set(id, !any ? R.no_moves : wins ? R.exit_win : !in ? (drawn ? R.exits_draw : R.exits_loss)
                                          : drawn ? R.inside_exit_draw : R.inside);
                        }
                });
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();

        // a cell evaluates its moves inside: a move to a loss, or every move to a win (its exits are in its code)
        enum class Summary { some_lost, all_won, other };
        auto const summarize = [&](std::uint64_t q, Pos const& p, bool stop_at_loss) {
                evals.fetch_add(1, std::memory_order_relaxed);
                std::uint64_t const gp = q % P, other = (1 - q / P) * P;
                bool all_won = true, some_lost = false;
                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        if (!inside_ref(m)) return true;
                        std::uint8_t const c = ld(other + successor_index(g, p, gp, m));
                        if (stop_at_loss && R.counts_loss[c]) { some_lost = true; return false; }
                        if (!R.counts_win[c]) { all_won = false; if (!stop_at_loss) return false; }
                        return true;
                });
                return some_lost ? Summary::some_lost : all_won ? Summary::all_won : Summary::other;
        };
        // a predecessor y of a decided q: its transition (on_loss or on_win); true if y changed
        auto const transition = [&](std::uint64_t y, bool q_lost) -> std::uint8_t {
                std::uint8_t c = cells.get(y);
                for (;;) {
                        std::uint8_t to = q_lost ? R.on_loss[c] : R.on_win[c];
                        if (to == c) return c;
                        if (to == EVALUATE) {
                                Summary const s = summarize(y, pos(y), true);
                                to = s == Summary::some_lost ? R.fwd_win[c] : s == Summary::all_won && R.lossable[c] ? R.fwd_loss[c] : c;
                                if (to == c) return c;
                        } else if (q_lost && R.test_loss[c]) {
                                captests.fetch_add(1, std::memory_order_relaxed);
                                if (has_capture(pos(y))) return c;      // a decided draw: not a real predecessor
                        }
                        if (cells.cas(y, c, to)) return to;
                }
        };
        int sweeps = 0, forward_passes = 0, levels = 0;
        std::uint64_t queued = 0;

        if (R.mode == Mode::sweeps) {
                std::vector<std::uint8_t> codes;                // the codes with an action, for the word-wise scan
                for (int c = 0; c < 256; ++c) if (R.act[std::size_t(c)] != NONE) codes.push_back(std::uint8_t(c));
                auto const handle = [&](std::uint64_t q) {
                        std::uint8_t const c = cells.get(q);            // only this cell's own loop writes this colour
                        switch (R.act[c]) {
                        case MARK_WINS:
                                cells.set(q, R.after[c]);
                                retro(q, pos(q), [&](std::uint64_t y) { transition(y, true); });
                                return true;
                        case MARK_CANDIDATES:
                                cells.set(q, R.after[c]);
                                retro(q, pos(q), [&](std::uint64_t y) { transition(y, false); });
                                return true;
                        case CHECK: {                                   // the delayed check; a loss marks its wins at once
                                Pos const p = pos(q);
                                if (summarize(q, p, false) != Summary::all_won) { cells.set(q, R.check_fail); return true; }
                                cells.set(q, R.check_loss);
                                retro(q, p, [&](std::uint64_t y) { transition(y, true); });
                                return true;
                        }
                        default: return false;
                        }
                };
                for (int idle = 0; idle < 2; ++sweeps) {
                        int const col = sweeps % 2;
                        std::atomic<bool> work{ false };
                        for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                                if (cells.scan(col, lo, hi, codes, handle)) work.store(true, std::memory_order_relaxed);
                        });
                        idle = work.load() ? 0 : idle + 1;
                }
        } else {
                // forward passes in place: a cell evaluates its moves inside and writes only itself
                std::vector<std::uint64_t> queue;
                bool record = false;
                for (int quiet = 0; quiet < 2; ++sweeps) {              // until two passes change nothing, or the queue takes over
                        std::uint64_t const base = std::uint64_t(sweeps % 2) * P;
                        std::atomic<std::uint64_t> changes{ 0 };
                        std::vector<std::vector<std::uint64_t>> rec(record ? num_blocks(P) : 0);
                        for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                                std::uint64_t n = 0;
                                for (std::uint64_t q = base + lo; q < base + hi; ++q) {
                                        std::uint8_t const c = cells.get(q);
                                        if (!R.fwd[c]) continue;
                                        Pos const p = pos(q);
                                        if (R.test_fwd[c]) {
                                                captests.fetch_add(1, std::memory_order_relaxed);
                                                if (has_capture(p)) continue;           // a decided draw
                                        }
                                        Summary const sm = summarize(q, p, true);
                                        std::uint8_t const to = sm == Summary::some_lost ? R.fwd_win[c] : sm == Summary::all_won && R.lossable[c] ? R.fwd_loss[c] : c;
                                        if (to == c) continue;
                                        cells.set(q, to);
                                        ++n;
                                        if (record) rec[lo / block_size].push_back(q);
                                }
                                changes.fetch_add(n, std::memory_order_relaxed);
                        });
                        ++forward_passes;
                        if (record) { for (auto& v : rec) queue.insert(queue.end(), v.begin(), v.end()); break; }
                        quiet = changes.load() == 0 ? quiet + 1 : 0;
                        static std::uint64_t const qd = std::getenv("EGDB_WDL2_Q") ? std::uint64_t(std::atoll(std::getenv("EGDB_WDL2_Q"))) : 32;
                        if (quiet == 0 && changes.load() < T / qd) record = true;     // the next pass seeds the queue
                }
                // the queue, in levels: each level's predecessors, decided in place, are the next level
                while (!queue.empty()) {
                        ++levels;
                        queued += queue.size();
                        std::vector<std::vector<std::uint64_t>> next(num_blocks(queue.size()));
                        for_blocks(policy, queue.size(), [&](std::uint64_t lo, std::uint64_t hi) {
                                auto& out = next[lo / block_size];
                                for (std::uint64_t j = lo; j < hi; ++j) {
                                        std::uint64_t const q = queue[j];
                                        bool const q_lost = R.counts_loss[ld(q)];
                                        retro(q, pos(q), [&](std::uint64_t y) {
                                                std::uint8_t const before = ld(y);
                                                std::uint8_t const after = transition(y, q_lost);
                                                if (after != before && (R.counts_win[after] || R.counts_loss[after])) out.push_back(y);
                                        });
                                }
                        });
                        queue.clear();
                        for (auto& v : next) queue.insert(queue.end(), v.begin(), v.end());
                }
        }
        double const t_rounds = seconds_since(t1);
        for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                for (std::uint64_t id = lo; id < hi; ++id) {
                        std::uint8_t const c = cells.get(id);
                        std::uint16_t const v = R.counts_win[c] ? win(1) : R.counts_loss[c] ? loss(2) : 0;     // placeholder depths
                        if (v != 0) sink.put(int(id / P), id % P, pos(id), v);
                }
        });
        g_stats.rounds += seconds_since(t1);
        std::cout << "wdl" << g_wdl << " steps (" << Cells::name << ", table " << cells.bytes() << " bytes): rounds " << t_rounds << " s, " << sweeps << " sweeps";
        if (R.mode == Mode::forward_then_queue) std::cout << " (" << forward_passes << " forward), queue " << queued << " entries in " << levels << " levels";
        std::cout << ", evaluations " << evals.load() << ", capture tests " << captests.load() << std::endl;
}

// wdl in four states (UNKNOWN, WIN, LOSS, ANY_DRAW), the engine's shape without its fresh and candidate codes:
//   pass 0      as wdl2's: ANY_DRAW is an exit that draws (a decided capture draw, or at least a draw)
//   the losses  every loss marks its predecessors won exactly once: pass 0's in one scan, a later one when it is found.
//               An UNKNOWN predecessor directly, an ANY_DRAW one after a capture test (a capture draw is decided)
//   forward     passes over the UNKNOWN cells only, alternating between the colours: every move inside to a WIN is a
//               loss. ANY_DRAW cells are never evaluated: they can only become wins, through the marks
//   the queue   when a pass changes little (fewer than 1 in EGDB_WDL2_Q positions, default 8), the wins written by the
//               next two passes (one per colour) are recorded and then propagated in levels: the UNKNOWN predecessors
//               of a queued win are evaluated at once
template<class Cells, class ExecutionPolicy>
void solve_group_wdl4s(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        using namespace wdlx;
        std::uint64_t const P = g.P, T = 2 * P, NB = num_blocks(P);
        auto const pos = [&](std::uint64_t id) { return g.pos(id % P, int(id / P)); };
        Cells cells(P, UNKNOWN);
        std::atomic<std::uint64_t> evals{ 0 }, captests{ 0 };
        auto const t0 = std::chrono::steady_clock::now();
        for (int col = 0; col < 2; ++col)
                for_blocks(policy, P, [&](std::uint64_t lo0, std::uint64_t hi0) {
                        for (std::uint64_t id = std::uint64_t(col) * P + lo0; id < std::uint64_t(col) * P + hi0; ++id) {
                                Pos const p = pos(id);
                                bool any = false, in = false, drawn = false, wins = false;
                                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                                        any = true;
                                        if (inside_ref(m)) { in = true; return true; }
                                        std::uint8_t const r = next_wdl(p, to_move(p, m));
                                        if (r == WDL_LOSS) wins = true;
                                        else if (r == WDL_DRAW) drawn = true;
                                        return true;
                                });
                                cells.set(id, !any ? LOSS : wins ? WIN : drawn ? ANY_DRAW : !in ? LOSS : UNKNOWN);
                        }
                });
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();
        thread_local std::vector<std::uint64_t>* rec = nullptr;         // this thread's record of the wins it writes
        thread_local std::uint64_t n_ev = 0, n_ct = 0, n_ch = 0;
        // q is lost: its predecessors are won
        auto const mark_wins = [&](std::uint64_t q, Pos const& p) {
                std::uint64_t const other = (1 - q / P) * P;
                for_each_inside_predecessor(g, p, q % P, [&](std::uint64_t i) {
                        std::uint64_t const y = other + i;
                        std::uint8_t c = cells.get(y);
                        if (c == ANY_DRAW) { ++n_ct; if (has_capture(pos(y))) return; }
                        while (c == UNKNOWN || c == ANY_DRAW)
                                if (cells.cas(y, c, WIN)) { ++n_ch; if (rec) rec->push_back(y); return; }
                });
        };
        auto const all_won = [&](std::uint64_t q, Pos const& p) {
                ++n_ev;
                std::uint64_t const gp = q % P, other = (1 - q / P) * P;
                return for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        return !inside_ref(m) || cells.get(other + successor_index(g, p, gp, m)) == WIN;
                });
        };
        auto const flush = [&](std::atomic<std::uint64_t>& changes) {
                evals.fetch_add(n_ev, std::memory_order_relaxed); captests.fetch_add(n_ct, std::memory_order_relaxed);
                changes.fetch_add(n_ch, std::memory_order_relaxed);
                n_ev = n_ct = n_ch = 0;
        };
        std::atomic<std::uint64_t> dummy{ 0 };
        for (int col = 0; col < 2; ++col)                       // pass 0's losses
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        rec = nullptr;
                        for (std::uint64_t q = std::uint64_t(col) * P + lo; q < std::uint64_t(col) * P + hi; ++q)
                                if (cells.get(q) == LOSS) mark_wins(q, pos(q));
                        flush(dummy);
                });
        static std::uint64_t const qd = std::getenv("EGDB_WDL2_Q") ? std::uint64_t(std::atoll(std::getenv("EGDB_WDL2_Q"))) : 8;
        int passes = 0, levels = 0, recording = 0, quiet = 0;
        std::uint64_t queued = 0;
        std::vector<std::uint64_t> queue;
        for (; quiet < 2; ++passes) {
                int const col = passes % 2;
                std::atomic<std::uint64_t> changes{ 0 };
                std::vector<std::vector<std::uint64_t>> recs(recording ? NB : 0);
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        rec = recording ? &recs[lo / block_size] : nullptr;
                        for (std::uint64_t q = std::uint64_t(col) * P + lo; q < std::uint64_t(col) * P + hi; ++q) {
                                if (cells.get(q) != UNKNOWN) continue;
                                Pos const p = pos(q);
                                if (!all_won(q, p)) continue;
                                cells.set(q, LOSS);             // only this block writes its colour in a forward pass
                                ++n_ch;
                                mark_wins(q, p);
                        }
                        rec = nullptr;
                        flush(changes);
                });
                for (auto& v : recs) queue.insert(queue.end(), v.begin(), v.end());
                quiet = changes.load() == 0 ? quiet + 1 : 0;
                if (recording && ++recording == 3) { ++passes; break; }  // both colours recorded: the queue takes over
                if (!recording && quiet == 0 && changes.load() < T / qd) recording = 1;
        }
        if (quiet == 2) queue.clear();
        static bool const uniq = std::getenv("EGDB_WDL2_UNIQ") != nullptr;
        std::uint64_t cand_raw = 0, cand_max = 0;
        // EGDB_WDL2_UNIQ: the candidates of a level (the UNKNOWN predecessors of its wins) as a flat_set, each checked
        // once. Every block of the queue fills its own flat_set with one range insertion (a sort and a unique of its
        // candidates); the sets are then merged in pairs, in parallel (linear merges of sorted unique ranges), into the
        // level's set. EGDB_WDL2_UNIQ=vector: one vector of all candidates, sorted and uniqued
        static bool const as_vector = uniq && std::string(std::getenv("EGDB_WDL2_UNIQ")) == "vector";
        // the queue's own chunks (entries per unit of work; EGDB_WDL2_CHUNK, default the table's block): a larger chunk
        // removes more duplicates before the merges and leaves fewer sets to merge
        static std::uint64_t const chunk = std::getenv("EGDB_WDL2_CHUNK") ? std::uint64_t(std::atoll(std::getenv("EGDB_WDL2_CHUNK"))) : block_size;
        auto const for_chunks = [&](std::uint64_t n, auto&& fn) {
                std::vector<std::uint64_t> starts;
                for (std::uint64_t lo = 0; lo < n; lo += chunk) starts.push_back(lo);
                std::for_each(policy, starts.begin(), starts.end(), [&](std::uint64_t lo) { fn(lo, std::min(n, lo + chunk)); });
        };
        while (uniq && !queue.empty()) {
                ++levels;
                queued += queue.size();
                std::uint64_t const nq = (queue.size() + chunk - 1) / chunk;
                std::vector<FlatSet<std::uint64_t>> sets(nq);
                std::vector<std::vector<std::uint64_t>> part(as_vector ? nq : 0);
                std::atomic<std::uint64_t> raw{ 0 };
                for_chunks(queue.size(), [&](std::uint64_t lo, std::uint64_t hi) {
                        std::vector<std::uint64_t> out;
                        for (std::uint64_t j = lo; j < hi; ++j) {
                                std::uint64_t const q = queue[j], other = (1 - q / P) * P;
                                for_each_inside_predecessor(g, pos(q), q % P, [&](std::uint64_t i) {
                                        if (cells.get(other + i) == UNKNOWN) out.push_back(other + i);
                                });
                        }
                        raw.fetch_add(out.size(), std::memory_order_relaxed);
                        if (as_vector) part[lo / chunk] = std::move(out);
                        else sets[lo / chunk].insert(out.begin(), out.end());
                });
                cand_raw += raw.load();
                FlatSet<std::uint64_t> level;
                if (as_vector) {
                        std::vector<std::uint64_t> cand;
                        for (auto& v : part) cand.insert(cand.end(), v.begin(), v.end());
                        part.clear();
                        std::sort(policy, cand.begin(), cand.end());
                        cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
                        level.insert(EGDB_SORTED_UNIQUE, cand.begin(), cand.end());
                } else {
                        for (std::uint64_t step = 1; step < nq; step *= 2) {    // merge in pairs
                                std::vector<std::uint64_t> idx;
                                for (std::uint64_t k = 0; k + step < nq; k += 2 * step) idx.push_back(k);
                                std::for_each(policy, idx.begin(), idx.end(), [&](std::uint64_t k) {
                                        sets[k].insert(EGDB_SORTED_UNIQUE, sets[k + step].begin(), sets[k + step].end());
                                        FlatSet<std::uint64_t>().swap(sets[k + step]);
                                });
                        }
                        level = std::move(sets[0]);
                }
                sets.clear();
                cand_max = std::max<std::uint64_t>(cand_max, level.size());
                std::vector<std::vector<std::uint64_t>> next(num_blocks(level.size()));
                auto const first = level.begin();
                for_blocks(policy, level.size(), [&](std::uint64_t lo, std::uint64_t hi) {
                        rec = &next[lo / block_size];
                        for (std::uint64_t j = lo; j < hi; ++j) {
                                std::uint64_t const y = *(first + std::ptrdiff_t(j));
                                Pos const py = pos(y);
                                if (!all_won(y, py)) continue;
                                std::uint8_t c = UNKNOWN;
                                while (c == UNKNOWN)
                                        if (cells.cas(y, c, LOSS)) { mark_wins(y, py); break; }
                        }
                        rec = nullptr;
                        flush(dummy);
                });
                queue.clear();
                for (auto& v : next) queue.insert(queue.end(), v.begin(), v.end());
        }
        if (uniq) std::cout << "uniqued queue: candidates " << cand_raw << " before, largest level " << cand_max << " after" << std::endl;
        while (!queue.empty()) {
                ++levels;
                queued += queue.size();
                std::vector<std::vector<std::uint64_t>> next(num_blocks(queue.size()));
                for_blocks(policy, queue.size(), [&](std::uint64_t lo, std::uint64_t hi) {
                        rec = &next[lo / block_size];
                        for (std::uint64_t j = lo; j < hi; ++j) {
                                std::uint64_t const q = queue[j], other = (1 - q / P) * P;
                                for_each_inside_predecessor(g, pos(q), q % P, [&](std::uint64_t i) {
                                        std::uint64_t const y = other + i;
                                        if (cells.get(y) != UNKNOWN) return;
                                        Pos const py = pos(y);
                                        if (!all_won(y, py)) return;
                                        std::uint8_t c = UNKNOWN;
                                        while (c == UNKNOWN)
                                                if (cells.cas(y, c, LOSS)) { mark_wins(y, py); return; }
                                });
                        }
                        rec = nullptr;
                        flush(dummy);
                });
                queue.clear();
                for (auto& v : next) queue.insert(queue.end(), v.begin(), v.end());
        }
        double const t_rounds = seconds_since(t1);
        for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                for (std::uint64_t id = lo; id < hi; ++id) {
                        std::uint8_t const c = cells.get(id);
                        if (c == WIN || c == LOSS) sink.put(int(id / P), id % P, pos(id), c == WIN ? win(1) : loss(2));
                }
        });
        g_stats.rounds += seconds_since(t1);
        std::cout << "wdl 4 states steps (" << Cells::name << ", table " << cells.bytes() << " bytes): rounds " << t_rounds << " s, " << passes
                  << " forward passes, queue " << queued << " entries in " << levels << " levels, evaluations " << evals.load()
                  << ", capture tests " << captests.load() << std::endl;
}

bool g_wdl_bits2 = false;                                       // wdl bits=2: wdl2's cells in 2 bits
bool g_wdl_nibbles = false;                                     // EGDB_WDL_NIBBLES=1: the WDL loops' cells as nibbles

template<class ExecutionPolicy>
void solve_group_wdl(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        if (g_wdl_bits2 && g_wdl == 2) solve_group_wdl4s<wdlx::Bits2Cells>(g, sink, policy);
        else if (g_wdl_nibbles) solve_group_wdl_in<wdlx::NibbleCells>(g, sink, policy);
        else solve_group_wdl_in<wdlx::ByteCells>(g, sink, policy);
}

// ---------------------------------------------------------------- one group: WDL with DTZ (or DTC) as a by-product
//
// `wdlz` (synthesis 7.8): the WDL loop with rtbgen's ply discipline, and a log of the plies. In DTZ and DTC every exit
// has depth 1 (a zeroing move or a conversion ends the count), so no cell holds a depth: a value's depth is the round
// that decides it, and each round logs its decisions, per colour, as a zstd bit map per block of the scans (in RAM for
// now: the same data an append-only file would hold). DTZ has no parity, so a round's check must tell the wins of the
// previous ply from those of the current one: the fresh codes come in two generations, by the parity of the ply. Ten
// states, 4 bits per side to move (a byte for now):
//   UNKNOWN, CHANGED, EXIT_DRAW (an exit draws, moves inside remain), CAPT_DRAW (decided draw), WIN, LOSS (propagated),
//   W[g], L[g] (decided at a ply of parity g, not propagated yet)
// Pass 0: no moves L[0]; an exit wins W[1] (a win in 1, final); only exits, all lose L[1]; an exit draws EXIT_DRAW or
// CAPT_DRAW. Round n, both colours, three scans:
//   A    the losses of ply n - 1 mark their predecessors W[n % 2] (over UNKNOWN, CHANGED, EXIT_DRAW), become LOSS, logged
//   B1   the wins of ply n - 1 mark their predecessors CHANGED (over UNKNOWN), become WIN, logged
//   B2   a candidate is lost in n (L[n % 2]) if every move inside reaches a WIN (not a W[n % 2]: a win in n)
// The merge reads, per block, the pieces of every segment that covers it, and gives each decided position its depth.
namespace wdlzx {
constexpr std::uint8_t WIN = 3, W0 = 4, W1 = 5, L0 = 0xf6, L1 = 0xf7, LOSS = 0xf9, CAPT_DRAW = 0xfa, EXIT_DRAW = 0xfb,
                       CHANGED = 0xfd, UNKNOWN = 0xfe;
constexpr std::uint8_t W(int g) { return std::uint8_t(W0 + g); }
constexpr std::uint8_t L(int g) { return std::uint8_t(L0 + g); }
}

template<class ExecutionPolicy>
void solve_group_wdlz(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        using namespace wdlzx;
        if (g_metric == Metric::dtm) { std::cerr << "wdlz: dtz or dtc only (in dtm an exit carries a depth)" << std::endl; std::abort(); }
        std::uint64_t const P = g.P, T = 2 * P, NB = num_blocks(P);
        auto const pos = [&](std::uint64_t id) { return g.pos(id % P, int(id / P)); };
        std::vector<std::uint8_t> table(T, UNKNOWN);
        std::uint8_t* const cells = table.data();
        auto const ld = [&](std::uint64_t id) { return std::atomic_ref<std::uint8_t>(cells[id]).load(std::memory_order_relaxed); };
        auto const retro = [&](std::uint64_t id, Pos const& p, auto&& f) {
                std::uint64_t const other = (1 - id / P) * P;
                for_each_inside_predecessor(g, p, id % P, [&](std::uint64_t i) { f(other + i); });
        };
        auto const set_win = [&](std::uint64_t y, std::uint8_t v) {
                std::atomic_ref<std::uint8_t> a(cells[y]);
                std::uint8_t c = a.load(std::memory_order_relaxed);
                while (c == UNKNOWN || c == CHANGED || c == EXIT_DRAW)
                        if (a.compare_exchange_weak(c, v, std::memory_order_relaxed)) return;
        };
        auto const set_changed = [&](std::uint64_t y) {
                std::uint8_t c = UNKNOWN;
                std::atomic_ref<std::uint8_t>(cells[y]).compare_exchange_strong(c, CHANGED, std::memory_order_relaxed);
        };
        std::atomic<std::uint64_t> evals{ 0 }, log_bytes{ 0 };

        // pass 0: the exits as wdl (a zeroing move or a conversion: depth 1 whatever comes after)
        auto const t0 = std::chrono::steady_clock::now();
        for (int col = 0; col < 2; ++col)
                for_blocks(policy, P, [&](std::uint64_t lo0, std::uint64_t hi0) {
                        for (std::uint64_t id = std::uint64_t(col) * P + lo0; id < std::uint64_t(col) * P + hi0; ++id) {
                                Pos const p = pos(id);
                                bool any = false, in = false, drawn = false, wins = false;
                                for_each_move(pad_pos(p), [&](MoveRef const& m) {
                                        any = true;
                                        if (inside_ref(m)) { in = true; return true; }
                                        std::uint8_t const r = next_wdl(p, to_move(p, m));
                                        if (r == WDL_LOSS) wins = true;
                                        else if (r == WDL_DRAW) drawn = true;
                                        return true;
                                });
                                cells[id] = !any ? L(0) : wins ? W(1) : !in ? (drawn ? CAPT_DRAW : L(1)) : drawn ? EXIT_DRAW : UNKNOWN;
                        }
                });
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();

        // the log: segments of (depth, colour), a zstd bit map per block of the scans (empty if nothing was logged)
        struct Segment { int depth, col; std::vector<std::vector<char>> chunk; };
        std::vector<Segment> log;
        constexpr std::uint64_t ones = 0x0101010101010101ull, low7 = 0x7f7f7f7f7f7f7f7full;
        auto const zero_bytes = [](std::uint64_t x) { return ~(((x & low7) + low7) | x | low7); };
        // one scan of a colour for one code: handle(q) for each cell holding it; with a depth >= 0, the cells are logged
        auto const scan = [&](int col, std::uint8_t code, int depth, auto&& handle) {
                std::uint64_t const base = std::uint64_t(col) * P;
                Segment seg{ depth, col, {} };
                if (depth >= 0) seg.chunk.resize(NB);
                std::atomic<bool> any{ false };
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::array<std::uint64_t, block_size / 64> bits{};
                        bool hit = false;
                        auto const one = [&](std::uint64_t q) {
                                handle(q);
                                hit = true;
                                if (depth >= 0) bits[(q - base - lo) / 64] |= std::uint64_t(1) << ((q - base - lo) % 64);
                        };
                        std::uint64_t const pt = ones * code;
                        std::uint64_t q = base + lo, end = base + hi;
                        for (; q < end && q % 8 != 0; ++q) if (cells[q] == code) one(q);
                        for (; q + 8 <= end; q += 8) {
                                std::uint64_t w;
                                std::memcpy(&w, cells + q, 8);
                                for (std::uint64_t m = zero_bytes(w ^ pt); m != 0; m &= m - 1) one(q + std::uint64_t(std::countr_zero(m)) / 8);
                        }
                        for (; q < end; ++q) if (cells[q] == code) one(q);
                        if (!hit) return;
                        any.store(true, std::memory_order_relaxed);
                        if (depth < 0) return;
                        auto& z = seg.chunk[lo / block_size];
                        z.resize(ZSTD_compressBound(sizeof bits));
                        z.resize(zcompress(z.data(), z.size(), bits.data(), sizeof bits, 1));
                        log_bytes.fetch_add(z.size(), std::memory_order_relaxed);
                });
                if (depth >= 0 && any.load()) log.push_back(std::move(seg));
                return any.load();
        };
        auto const check_loss = [&](std::uint64_t q, int n) {   // every move inside reaches a WIN (a win in fewer than n)
                evals.fetch_add(1, std::memory_order_relaxed);
                Pos const p = pos(q);
                std::uint64_t const gp = q % P, other = (1 - q / P) * P;
                bool const all = for_each_move(pad_pos(p), [&](MoveRef const& m) {
                        return !inside_ref(m) || ld(other + successor_index(g, p, gp, m)) == WIN;
                });
                cells[q] = all ? L(n % 2) : UNKNOWN;
        };
        int n = 1;
        for (int idle = 0;; ++n) {                              // two idle rounds: pass 0's codes of parity 1 wait for round 2
                bool work = false;
                int const gp = (n - 1) % 2, gn = n % 2;
                for (int col = 0; col < 2; ++col)               // A: the losses of ply n - 1 -> wins in n
                        work |= scan(col, L(gp), n - 1, [&](std::uint64_t q) {
                                cells[q] = LOSS;
                                retro(q, pos(q), [&](std::uint64_t y) { set_win(y, W(gn)); });
                        });
                for (int col = 0; col < 2; ++col)               // B1: the wins of ply n - 1 -> candidates
                        work |= scan(col, W(gp), n - 1, [&](std::uint64_t q) {
                                cells[q] = WIN;
                                retro(q, pos(q), set_changed);
                        });
                for (int col = 0; col < 2; ++col)               // B2: the candidates -> losses in n
                        work |= scan(col, CHANGED, -1, [&](std::uint64_t q) { check_loss(q, n); });
                idle = work ? 0 : idle + 1;
                if (idle == 2) break;
        }
        double const t_rounds = seconds_since(t1);

        // the merge: per block, the pieces of every segment that covers it give the depths
        auto const t2 = std::chrono::steady_clock::now();
        std::vector<std::vector<std::uint32_t>> covers[2];
        for (int col = 0; col < 2; ++col) covers[col].resize(NB);
        for (std::uint32_t k = 0; k < log.size(); ++k)
                for (std::uint64_t b = 0; b < NB; ++b)
                        if (!log[k].chunk[b].empty()) covers[log[k].col][b].push_back(k);
        std::atomic<bool> missing{ false };
        for (int col = 0; col < 2; ++col)
                for_blocks(policy, P, [&](std::uint64_t lo, std::uint64_t hi) {
                        std::uint64_t const b = lo / block_size, base = std::uint64_t(col) * P;
                        std::array<std::uint16_t, block_size> depth;
                        depth.fill(0xffff);
                        for (std::uint32_t k : covers[col][b]) {
                                std::array<std::uint64_t, block_size / 64> bits{};
                                auto const& z = log[k].chunk[b];
                                std::size_t const r = zdecompress(bits.data(), sizeof bits, z.data(), z.size());
                                if (ZSTD_isError(r)) { std::cerr << "zstd: " << ZSTD_getErrorName(r) << std::endl; std::abort(); }
                                for (std::size_t w = 0; w < bits.size(); ++w)
                                        for (std::uint64_t m = bits[w]; m != 0; m &= m - 1)
                                                depth[w * 64 + std::size_t(std::countr_zero(m))] = std::uint16_t(log[k].depth);
                        }
                        for (std::uint64_t q = base + lo; q < base + hi; ++q) {
                                std::uint8_t const c = cells[q];
                                bool const w = c == WIN, l = c == LOSS;
                                if (c == W0 || c == W1 || c == L0 || c == L1 || c == CHANGED) { missing.store(true, std::memory_order_relaxed); continue; }
                                if (!w && !l) continue;
                                std::uint16_t const d = depth[q - base - lo];
                                if (d == 0xffff) { missing.store(true, std::memory_order_relaxed); continue; }
                                sink.put(col, q % P, pos(q), w ? win(d) : loss(d));
                        }
                });
        if (missing.load()) { std::cerr << "wdlz: a decided position without a logged depth, or a fresh code left" << std::endl; std::abort(); }
        g_stats.rounds += seconds_since(t1);
        std::cout << "wdlz steps: rounds " << t_rounds << " s (" << n << " rounds), merge " << seconds_since(t2) << " s, log "
                  << log.size() << " segments, " << log_bytes.load() << " bytes, checks " << evals.load() << std::endl;
}

// ---------------------------------------------------------------- one group: pass 0 and the rounds

// The values go to the depth sink: frontier rounds never read them back, so they write straight into it; scan mode
// finds its frontier by scanning the values, so it keeps them in an array of the group and hands them over at the end.
template<class ExecutionPolicy>
void solve_group(Group const& g, DepthSink<std::uint16_t>& sink, ExecutionPolicy const& policy)
{
        if (g_engine) { solve_group_eng(g, sink, policy); return; }
        if (g_wdl == 4) { solve_group_wdlz(g, sink, policy); return; }
        if (g_wdl != 0) { solve_group_wdl(g, sink, policy); return; }
        if (g_cell8 && g_rtb) { solve_group_rtb(g, sink, policy); return; }
        if (g_cell8) { solve_group_cell8(g, sink, policy); return; }
        std::uint64_t const P = g.P, T = 2 * P;                 // position id = stm * P + index in the group
        auto const pos = [&](std::uint64_t id) { return g.pos(id % P, int(id / P)); };
        std::vector<std::uint16_t> v(g_frontier ? 0 : T, 0);    // scan mode only
        auto const set_value = [&](std::uint64_t id, Pos const& p, std::uint16_t value) {
                if (g_frontier) sink.put(int(id / P), id % P, p, value);
                else v[id] = value;
        };

        // pass 0: every position looks up its moves out of the group. Decided ones get their value; the others leave
        // bits (has a move inside; every exit loses; no exits) and, by level, their fastest win and slowest loss through
        // an exit. A block (block_size positions) owns the words of its bits and has its own lists, merged by level after.
        struct Entry { std::uint32_t level, id; };
        std::uint64_t const nblocks = num_blocks(T);
        std::vector<std::vector<Entry>> won_b(nblocks), lost_b(nblocks), ewin_b(nblocks), eloss_b(nblocks);
        Plane openp(T), lossable(T), exits_done(T);
        auto const t0 = std::chrono::steady_clock::now();
        for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {
                std::uint64_t const blk = lo / block_size;
                for (std::uint64_t id = lo; id < hi; ++id) {
                        Pos const p = pos(id);
                        auto const i = std::uint32_t(id);
                        bool any = false, in = false, drawn = false;
                        int w = INF, l = 0;
                        for_each_move(pad_pos(p), [&](MoveRef const& m) {      // a move inside needs no successor
                                any = true;
                                if (inside_ref(m)) { in = true; return true; }
                                std::uint16_t const x = move_value(p, to_move(p, m));
                                if (is_win(x)) w = std::min(w, plies(x));
                                else if (is_loss(x)) l = std::max(l, plies(x));
                                else drawn = true;
                                return true;
                        });
                        if (!any) { set_value(id, p, loss(0)); lost_b[blk].push_back({ 0, i }); continue; }
                        if (!in) {                                      // decided
                                if (w < INF) { set_value(id, p, win(w)); won_b[blk].push_back({ std::uint32_t(w), i }); }
                                else if (!drawn) { set_value(id, p, loss(l)); lost_b[blk].push_back({ std::uint32_t(l), i }); }
                                continue;
                        }
                        openp.set(id);
                        if (w < INF) ewin_b[blk].push_back({ std::uint32_t(w), i });
                        if (drawn || w < INF) continue;                 // lost only if every exit loses
                        lossable.set(id);
                        if (l == 0) exits_done.set(id);                 // no exits
                        else eloss_b[blk].push_back({ std::uint32_t(l), i });
                }
        });
        int max_seed = 0;
        for (auto const* parts : { &won_b, &lost_b, &ewin_b, &eloss_b })
                for (auto const& v_ : *parts)
                        for (auto const& e : v_) max_seed = std::max(max_seed, int(e.level));
        g_stats.pass0 += seconds_since(t0);
        auto const t1 = std::chrono::steady_clock::now();
        using List = std::vector<std::uint32_t>;
        auto const by_level = [&](std::vector<std::vector<Entry>>& parts) {    // in block order within a level
                std::vector<List> out(std::size_t(max_seed) + 1);
                for (auto& v_ : parts) {
                        for (auto const& e : v_) out[e.level].push_back(e.id);
                        std::vector<Entry>().swap(v_);
                }
                return out;
        };
        std::vector<List> const won_at = by_level(won_b), lost_at = by_level(lost_b), ewin_at = by_level(ewin_b),
                                eloss_at = by_level(eloss_b);
        auto const at = [&](std::vector<List> const& by, int n) -> List const& {
                static List const none;
                return n >= 0 && n < int(by.size()) ? by[std::size_t(n)] : none;
        };
        auto const for_list = [&](List const& l, auto&& f) {
                for_blocks(policy, l.size(), [&](std::uint64_t lo, std::uint64_t hi) { for (auto j = lo; j < hi; ++j) f(l[j]); });
        };
        auto const predecessors = [&](std::uint64_t q, auto&& f) {             // the other side to move
                std::uint64_t const off = (1 - q / P) * P;
                for_each_inside_predecessor(g, pos(q), q % P, [&](std::uint64_t i) { f(off + i); });
        };

        if (!g_frontier) {
                // rtbgen: every round scans the whole group for the values of the previous ply; the values are the state
                auto const check_loss = [&](std::uint64_t id, int n) {         // rtbgen's check_loss: lost in n?
                        if (!openp.test(id) || load(v[id]) != 0 || !lossable.test(id) || !exits_done.test(id)) return false;
                        Pos const p = pos(id);
                        std::uint64_t const gp = id % P, other = (1 - id / P) * P;
                        bool const lost = for_each_move(pad_pos(p), [&](MoveRef const& m) {    // every move inside to a win in fewer than n plies
                                if (!inside_ref(m)) return true;
                                std::uint16_t const x = load(v[other + successor_index(g, p, gp, m)]);
                                return is_win(x) && plies(x) < n;               // pass 0 decides wins of any depth
                        });
                        if (!lost) return false;
                        store(v[id], loss(n));
                        return true;
                };
                auto const mark_win = [&](std::uint64_t id, int n) {            // undecided: won in n
                        if (!openp.test(id) || load(v[id]) != 0) return false;
                        store(v[id], win(n));
                        return true;
                };
                for (int n = 1;; ++n) {
                        std::atomic<bool> found{ false };
                        auto const note = [&](bool b) { if (b) found.store(true, std::memory_order_relaxed); };
                        for_list(at(eloss_at, n), [&](std::uint64_t id) { exits_done.set_atomic(id); });   // exits lost by n
                        for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {         // losses in n
                                for (std::uint64_t q = lo; q < hi; ++q)
                                        if (n > 1 && load(v[q]) == win(n - 1))            // win(0) would be 0
                                                predecessors(q, [&](std::uint64_t id) { note(check_loss(id, n)); });
                        });
                        for_list(at(eloss_at, n), [&](std::uint64_t id) { note(check_loss(id, n)); });
                        for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {         // wins in n
                                for (std::uint64_t q = lo; q < hi; ++q)
                                        if (load(v[q]) == loss(n - 1))
                                                predecessors(q, [&](std::uint64_t id) { note(mark_win(id, n)); });
                        });
                        for_list(at(ewin_at, n), [&](std::uint64_t id) { note(mark_win(id, n)); });
                        if (!found && n > max_seed) {   // positions decided at max_seed are a frontier in max_seed + 1
                                g_stats.levels = std::max(g_stats.levels, std::uint64_t(n));
                                break;
                        }
                }
                for_blocks(policy, T, [&](std::uint64_t lo, std::uint64_t hi) {         // hand the values to the sink
                        for (std::uint64_t id = lo; id < hi; ++id)
                                if (v[id] != 0) sink.put(int(id / P), id % P, pos(id), v[id]);
                });
        } else {
                // frontiers: bit planes of the wins and losses found in the previous round, plus the lists by level of the
                // positions decided in pass 0 and of the exits; a round visits only these. The state the rounds test is
                // in cumulative bit planes, not in the values: won and lost hold every position decided at a level
                // below the round (pass-0 decisions join when their level comes round), so v is only written
                Plane won(T), lost(T), won_prev(T), lost_prev(T), won_new(T), lost_new(T);
                // rtbgen's delayed check (default): the unmoves only mark loss candidates in a bit plane, then each
                // candidate is checked once, against all its successors (EGDB_FRONTIER_INLINE: check at every unmove)
                static bool const delayed = std::getenv("EGDB_FRONTIER_INLINE") == nullptr;
                Plane cand(delayed ? T : 0);
                for (int n = 1;; ++n) {
                        for_list(at(eloss_at, n), [&](std::uint64_t id) { exits_done.set_atomic(id); });   // exits lost by n
                        // losses in n: lossable, exits lost by n, undecided, every move inside to a win of a level below n
                        auto const lose = [&](std::uint64_t id) {
                                if (!openp.test(id) || !lossable.test(id) || !exits_done.test(id) || won.test(id) || lost.test(id)) return;
                                Pos const p = pos(id);
                                std::uint64_t const gp = id % P, other = (1 - id / P) * P;
                                if (!for_each_move(pad_pos(p), [&](MoveRef const& m) { return !inside_ref(m) || won.test(other + successor_index(g, p, gp, m)); })) return;
                                sink.put(int(id / P), id % P, p, loss(n));
                                lost_new.set_atomic(id);
                        };
                        // wins in n: undecided, and not lost in n
                        auto const gain = [&](std::uint64_t id) {
                                if (!openp.test(id) || won.test(id) || lost.test(id) || lost_new.test(id)) return;
                                sink.put(int(id / P), id % P, pos(id), win(n));
                                won_new.set_atomic(id);
                        };
                        // losses in n: the predecessors of the wins in n - 1, and the exits losing in n
                        if (delayed) {
                                auto const mark = [&](std::uint64_t id) {
                                        if (openp.test(id) && lossable.test(id) && exits_done.test(id) && !won.test(id) && !lost.test(id))
                                                cand.set_atomic(id);
                                };
                                won_prev.for_each_par(policy, [&](std::uint64_t q) { predecessors(q, mark); });
                                for_list(at(won_at, n - 1), [&](std::uint64_t q) { predecessors(q, mark); });
                                for_list(at(eloss_at, n), mark);
                                cand.for_each_par(policy, lose);
                                for_blocks(policy, cand.w.size(), [&](std::uint64_t lo, std::uint64_t hi) { std::fill(cand.w.begin() + std::ptrdiff_t(lo), cand.w.begin() + std::ptrdiff_t(hi), 0); });
                        } else {
                                won_prev.for_each_par(policy, [&](std::uint64_t q) { predecessors(q, lose); });
                                for_list(at(won_at, n - 1), [&](std::uint64_t q) { predecessors(q, lose); });
                                for_list(at(eloss_at, n), lose);
                        }
                        // wins in n: the predecessors of the losses in n - 1, and the exits winning in n
                        lost_prev.for_each_par(policy, [&](std::uint64_t q) { predecessors(q, gain); });
                        for_list(at(lost_at, n - 1), [&](std::uint64_t q) { predecessors(q, gain); });
                        for_list(at(ewin_at, n), gain);
                        // commit level n: the new wins and losses, and the pass-0 decisions of level n
                        won_new.for_each_par(policy, [&](std::uint64_t q) { won.set(q); });
                        lost_new.for_each_par(policy, [&](std::uint64_t q) { lost.set(q); });
                        for_list(at(won_at, n), [&](std::uint64_t q) { won.set_atomic(q); });
                        for_list(at(lost_at, n), [&](std::uint64_t q) { lost.set_atomic(q); });
                        std::swap(won_prev, won_new);
                        std::swap(lost_prev, lost_new);
                        won_new.clear();
                        lost_new.clear();
                        g_stats.frontier += won_prev.count() + lost_prev.count();
                        if (won_prev.empty() && lost_prev.empty() && n > max_seed) {
                                g_stats.levels = std::max(g_stats.levels, std::uint64_t(n));
                                break;
                        }
                }
        }
        g_stats.rounds += seconds_since(t1);
}

// ---------------------------------------------------------------- one material

std::uint64_t g_mem_mb = 0;                                     // the job's memory claim in MB (0: none)

bool g_group_files = true;                                      // the depth sink: group files (false: the material in RAM)
bool g_byte_sink = true;                                        // the material in RAM: the 8-bit sink (false: the 16-bit array)
bool g_sink_auto = true;                                        // choose the sink by the memory claim

// the memory a build of c needs. Rung 0 keeps the material's 16-bit values in RAM (the array sink, both sides to
// move), rung 1 only the current group's (the group sink); both hold the largest group's bit planes and level lists,
// and in scan mode also its value array
// the probe files a build of c maps (the .dtm of every material it can reach): their pages count in the resident set as
// they are touched. An upper bound before they exist: a quarter byte per position (RePair stores 8-piece dtm tables
// in well under that)
std::uint64_t input_bytes(Material c)
{
        std::uint64_t inputs = 0;               // the full files compress less (no don't-cares): half a byte per position
        for (Material const s : successors_of(c)) inputs += std::uint64_t(sides(s)) * mat_index(s).size / (g_full ? 2 : 4);
        return inputs;
}

MemoryNeed memory_need(Material c)
{
        MemoryNeed m;
        MatIndex const& mi = mat_index(c);
        auto const groups = groups_of(c);
        m.slots = mi.size;
        for (auto const& g : groups) m.add(g);
        // a one-sided material: one side's positions; one table in the engine when it is solved whole (see solve_group_engine)
        bool const one = one_sided(c), one_table = one && g_engine && g_byte_sink && g_metric == Metric::dtm && g_eng.bits == 8 && groups.size() == 1 && groups[0].all;
        if (one) m.positions = m.slots;
        std::uint64_t const T = (one_table ? 1 : 2) * m.max_group;
        // 10 bit planes (has a move inside, every exit loses, exits lost by now, won, lost, four frontiers, candidates); the level
        // lists with pass 0's per-block entries while they are merged (8 + 4 bytes per entry, at most one per position
        // and side to move counted); the scan mode's value array; the groups' own memory (MemoryNeed::meta)
        // the engine: the table (bits per cell) and its snapshots (compressed; an eighth of a byte per cell allowed), and
        // for 2 bits the queue of wins (it starts below 1 change in 8 cells, 8 bytes each)
        // The table is the bytes sink's planes when they are lent (ByteSink::lend: the material one group, byte cells, no
        // dual order), then counted once, in sink_bytes
        bool const whole = groups.size() == 1 && (groups[0].all || groups[0].configurations() == 1) && groups[0].P == mi.size;
        bool const lent = g_engine && g_byte_sink && g_eng.bits == 8 && g_eng.ordered && whole && g_dual_index == 0 && (!one || one_table);
        std::uint64_t const engine = (lent ? 0 : (T * std::uint64_t(g_eng.bits) + 7) / 8) + T / 8 + (g_eng.bits == 2 ? T : 0);
        std::uint64_t const transient = g_engine ? engine : g_cell8 ? T + 12 * T : 10 * ((T + 63) / 64) * 8 + 12 * T + (g_frontier ? 0 : 2 * T);
        // the probe files at the end, a sub-table at a time (rpvf::pair_wide): RePair's tables (96 MB) and a table of
        // 64 MB per thread, its sequence (a byte per position), the don't-care bits, the pages of the sub-table (at
        // most a byte per position). The full file's sub-tables come first, the same, without don't-care bits
        std::uint64_t const writing = ((96 + 64 * std::uint64_t(std::max(1u, std::thread::hardware_concurrency()))) << 20) + mi.size
                                      + std::uint64_t(sides(c)) * mi.size / 8 + mi.size;
        // the memory-mapped files count in the resident set as their pages are touched: the inputs (the probe files of
        // the materials the moves lead into) and, at rung 1, the group-order files of the material itself (read by the
        // lookups into earlier groups and by the final pass)
        std::uint64_t const inputs = input_bytes(c);
        std::uint64_t const sink_bytes = (g_byte_sink ? 2 * mi.size : 4 * mi.size) / (one && g_byte_sink ? 2 : 1);   // the sides it holds
        m.rung0 = FIXED_BYTES + m.meta(false) + inputs + sink_bytes + std::max(transient, writing);
        m.rung1 = FIXED_BYTES + m.meta(true) + inputs + 2 * T + 2 * m.positions + std::max(transient, writing);
        return m;
}

bool g_write_stats = false;                                     // the build option `stats`: a stats file per material

// The stats of a range of slots of one side to move: the wins and the losses by plies, the draws, and the longest win
// and loss at their first slot. The stats of two ranges combine with + in any order and grouping (the counts add, and
// a longest is the one with more plies, the one at the smaller slot on a tie), so a parallel reduction over the blocks
// gives exactly what one pass in slot order gives.
struct Longest {
        int plies = -1;                                         // -1: none
        std::uint64_t slot = 0;
        friend Longest longer(Longest const& a, Longest const& b)
        {
                if (a.plies != b.plies) return a.plies > b.plies ? a : b;
                return a.slot <= b.slot ? a : b;
        }
};
struct SideStats {
        std::vector<std::uint64_t> win, loss;                   // by plies
        std::uint64_t draws = 0;
        Longest longest_win, longest_loss;
        void add(std::uint64_t slot, std::uint16_t v)
        {
                if (v == 0) { ++draws; return; }                // a draw; else even is a win, odd a loss
                auto& count = is_win(v) ? win : loss;
                auto& longest = is_win(v) ? longest_win : longest_loss;
                auto const n = std::size_t(plies(v));
                if (count.size() <= n) count.resize(n + 1, 0);
                ++count[n];
                longest = longer(longest, Longest{ plies(v), slot });
        }
        friend SideStats operator+(SideStats a, SideStats const& b)
        {
                auto const sum = [](std::vector<std::uint64_t>& x, std::vector<std::uint64_t> const& y) {
                        if (x.size() < y.size()) x.resize(y.size(), 0);
                        for (std::size_t n = 0; n < y.size(); ++n) x[n] += y[n];
                };
                sum(a.win, b.win);
                sum(a.loss, b.loss);
                a.draws += b.draws;
                a.longest_win = longer(a.longest_win, b.longest_win);
                a.longest_loss = longer(a.longest_loss, b.longest_loss);
                return a;
        }
};

// The stats file (build option stats), log/gen/<name>.stats: per side to move, the
// legal positions won and lost in every number of plies (exact), the draws, and the longest win and loss with a
// position (as rtbgen --stats). Per side to move, one std::transform_reduce over the blocks, before the files are closed.
// value(side, slot): the value of every slot of both sides to move (a one-sided material: Black to move the mirror
// images); from the values in memory at the end of a gen, or after the fact from the final files (command stats)
template<class Value, class ExecutionPolicy>
void write_stats(std::string const& dir, Material c, MatIndex const& mi, Value const& value, ExecutionPolicy const& policy)
{
        std::vector<std::uint64_t> starts;
        for (std::uint64_t s = 0; s < mi.size; s += block_size) starts.push_back(s);
        auto const side_stats = [&](int side) {
                return std::transform_reduce(policy, starts.begin(), starts.end(), SideStats{}, std::plus<>{}, [&](std::uint64_t lo) {
                        SideStats st;
                        for (std::uint64_t j = lo; j < std::min(mi.size, lo + block_size); ++j) st.add(j, value(side, j));
                        return st;
                });
        };
        std::array<SideStats, 2> const st{ side_stats(0), side_stats(1) };
        std::string const path = dir + "/log/gen/" + probe_name(c) + ".stats";
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        std::ofstream f(path);
        f << "# " << probe_name(c) << " " << metric_name() << ": legal positions per side to move; plies exact\n";
        for (int side : { 0, 1 }) {
                SideStats const& S = st[std::size_t(side)];
                char const* const tm = side == 0 ? "wtm" : "btm";
                std::uint64_t const nw = std::reduce(S.win.begin(), S.win.end(), std::uint64_t(0));
                std::uint64_t const nl = std::reduce(S.loss.begin(), S.loss.end(), std::uint64_t(0));
                f << tm << "\twins\t" << nw << "\n" << tm << "\tdraws\t" << S.draws << "\n" << tm << "\tlosses\t" << nl << "\n";
                for (std::size_t n = 0; n < S.win.size(); ++n) if (S.win[n]) f << tm << "\twin\t" << n << "\t" << S.win[n] << "\n";
                for (std::size_t n = 0; n < S.loss.size(); ++n) if (S.loss[n]) f << tm << "\tloss\t" << n << "\t" << S.loss[n] << "\n";
                Pos p;
                if (S.longest_win.plies >= 0) { mi.pos(S.longest_win.slot, side, p); f << tm << "\tlongest win\t" << S.longest_win.plies << "\t" << fen_of(p) << "\n"; }
                if (S.longest_loss.plies >= 0) { mi.pos(S.longest_loss.slot, side, p); f << tm << "\tlongest loss\t" << S.longest_loss.plies << "\t" << fen_of(p) << "\n"; }
        }
}

// the files of a material (below): their sub-tables, a RePair grammar per file and side to move, one at a time (each
// on the run's threads), then the files packed from them at once
struct SubTables {
        std::array<std::vector<sl::Packed>, 3> t;               // the full file, the .dtm, the .wdl: per side to move (empty: not written)
        std::uint64_t left_out = 0;                             // the capture positions the .dtm and .wdl leave out (both sides)
};
struct FileBytes { std::array<std::uint64_t, 3> bytes{}; };    // as SubTables::t
void write_log_head();
template<class Value>
void full_sub_tables(Material c, Value const& value, SubTables& out);
template<class Value, class ExecutionPolicy>
void probe_sub_tables(Material c, Value const& value, ExecutionPolicy const& policy, SubTables& out);
FileBytes write_files(std::string const& dir, Material c, SubTables const& st);
void open_inputs(std::string const& dir, Material c);
template<class ExecutionPolicy>
void flatten_inputs(Material c, ExecutionPolicy const& policy);

// the peak resident set from now on (Linux only: elsewhere the peak stays the peak since the start)
void reset_peak_rss() { reset_peak_resident(); }

// the resident set now, in bytes
std::uint64_t rss_bytes() { return resident_bytes(); }


// gen of material c: its values in memory (the 8-bit sink; group files at rung 1), the materials its moves lead into
// read from their .dtm files, then its two probe files from the values in memory. No files besides the probe files
// (and the group files of rung 1, removed at the end)
template<class ExecutionPolicy>
bool build_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        auto groups = groups_of(c);
        if (g_mem_mb != 0 || g_sink_auto) {             // the claim against the estimates, and the sink
                MemoryNeed const need = memory_need(c);
                std::uint64_t const r0 = to_mb(need.rung0), r1 = to_mb(need.rung1);
                if (g_sink_auto) g_group_files = !(g_mem_mb == 0 || r0 <= g_mem_mb);
                std::uint64_t const used = g_group_files ? r1 : r0;
                std::cout << "memory: claim " << thousands(g_mem_mb) << " MB, rung 0 (" << (g_byte_sink ? "bytes" : "array") << ") " << thousands(r0) << " MB, rung 1 (group files) " << thousands(r1)
                          << " MB: " << (g_group_files ? "group files" : g_byte_sink ? "bytes" : "array");
                if (g_mem_mb != 0 && used > g_mem_mb) std::cout << " (over the claim: needs a lower rung, not implemented yet)";
                std::cout << std::endl;
        }
        open_inputs(dir, c);
        g_current = c;
        g_frozen = true;
        std::unique_ptr<DepthSink<std::uint16_t>> sink;
        if (g_group_files) {
                std::string const gdir = dir + "/groups";
                std::filesystem::create_directories(gdir + "/" + c.tree());   // GroupSink's files (removed when it goes)
                sink = std::make_unique<GroupSink<std::uint16_t>>(gdir, c, mi, groups);
        }
        else if (g_byte_sink) sink = std::make_unique<ByteSink>(c, mi);
        else sink = std::make_unique<ArraySink<std::uint16_t>>(mi);
        g_sink = sink.get();
        g_stats = {};
        auto const t0 = std::chrono::steady_clock::now();
        std::uint64_t positions = 0;
        if (one_sided(c)) pair_twins(groups);
        std::size_t solved = 0;
        for (std::size_t k = 0; k < groups.size(); ++k) {
                if (solved_with_twin(groups[k], k)) {           // its values came with its twin's
                        groups[k].load();
                        sink->twin_group(k, groups[k]);
                        positions += std::uint64_t(sides(c)) * groups[k].P;
                        if (!sink->keeps_groups()) groups[k].release();
                        continue;
                }
                ++solved;
                groups[k].load();                               // its list of configurations, if it has one
                sink->begin_group(k, groups[k]);
                solve_group(groups[k], *sink, policy);
                sink->end_group();
                positions += std::uint64_t(sides(c)) * groups[k].P;
                if (!sink->keeps_groups()) groups[k].release();
        }
        double const t_solve = seconds_since(t0);
        std::uint64_t const peak_solve = peak_rss_mb();
        auto* const bytes_sink = dynamic_cast<ByteSink*>(sink.get());
        if (bytes_sink && bytes_sink->beyond()) { std::cerr << "a depth beyond the last escape token" << std::endl; return false; }
        if (bytes_sink && bytes_sink->tokens()) std::cout << "escape tokens: " << bytes_sink->tokens() << " positions beyond the direct range" << std::endl;
        // the counts (wins and losses per side to move, the longest)
        std::atomic<std::uint64_t> wins[2]{}, losses[2]{};
        std::atomic<int> longest{ 0 };
        for (int side = 0; side < sides(c); ++side)
                for_blocks(policy, mi.size, [&](std::uint64_t a, std::uint64_t b) {
                        std::uint64_t nw = 0, nl = 0;
                        int lg = 0;
                        for (std::uint64_t j = a; j < b; ++j) {
                                std::uint16_t const v = sink->at(side, j);
                                nw += is_win(v);
                                nl += is_loss(v);
                                lg = std::max(lg, plies(v));
                        }
                        wins[side].fetch_add(nw, std::memory_order_relaxed);
                        losses[side].fetch_add(nl, std::memory_order_relaxed);
                        for (int cur = longest.load(); lg > cur && !longest.compare_exchange_weak(cur, lg);) {}
                });
        if (g_write_stats) write_stats(dir, c, mi, [&](int s, std::uint64_t i) { return sink->at(s, i); }, policy);
        // the probe files, from the values in memory (as rtbgen compresses its tables before it exits): the full
        // file's sub-tables (for the gens and vers that read c, and c's own ver) White then Black to move, then the
        // .dtm's, then the .wdl's, one at a time, each grammar on the run's threads in a byte per position; then the
        // files. A line each in the log, as each sub-table is done
        auto const tw = std::chrono::steady_clock::now();
        reset_peak_rss();
        auto const value = [&](int s, std::uint64_t i) { return sink->at(s, i); };
        SubTables st;
        std::printf("%s writing: %d sub-tables, one at a time on %d threads (resident %s MB)\n", rtb::date_time().c_str(), (g_full ? 3 : 2) * sides(c), g_threads,
                    thousands(rss_bytes() >> 20).c_str());
        write_log_head();
        if (g_full) full_sub_tables(c, value, st);
        probe_sub_tables(c, value, policy, st);
        FileBytes const fb = write_files(dir, c, st);
        double const t_write = seconds_since(tw);
        std::uint64_t const peak_write = peak_rss_mb();
        g_sink = nullptr;
        g_frozen = false;
        g_stats.write = t_write;
        double const sec = seconds_since(t0);
        if (one_sided(c)) { wins[1] = wins[0].load(); losses[1] = losses[0].load(); }    // Black to move: the mirror images
        std::cout << "material " << probe_name(c) << " " << metric_name() << (g_group_files ? " group files" : g_byte_sink ? " bytes" : " array") << ": "
                  << thousands(groups.size()) << " groups" << (solved != groups.size() ? " (" + thousands(solved) + " solved, the others with their twins)" : std::string()) << ", " << thousands(positions) << " positions, " << thousands(mi.size) << " slots, wins " << thousands(wins[0].load()) << " / "
                  << thousands(wins[1].load()) << ", losses " << thousands(losses[0].load()) << " / " << thousands(losses[1].load()) << " (White / Black to move), longest " << longest.load()
                  << " plies, peak RSS " << thousands(std::max(peak_solve, peak_write)) << " MB, " << duration(sec) << std::endl;
        std::cout << "probe files " << probe_path(dir, c, "dtm") << " " << thousands(fb.bytes[1]) << " bytes, " << probe_path(dir, c, "wdl") << " " << thousands(fb.bytes[2]) << " bytes ("
                  << thousands(st.left_out) << " capture positions left out): solve " << duration(t_solve) << ", peak RSS " << thousands(peak_solve) << " MB; probe files " << duration(t_write) << ", peak RSS "
                  << thousands(peak_write) << " MB" << std::endl;
        print_stats(c, positions, groups.size(), sec);
        return true;
}

std::vector<Material> open_store(std::string const& dir, int n);                // the probe files (below)
std::uint8_t probe_file_wdl(Pos const& p0);

// ---------------------------------------------------------------- checks

// The materials of a run are named by its pieces: `12` is every material of at most 12 pieces, `6v6` every material
// of at most 6 pieces against at most 6 (either colour: the set is closed under the colour mirror, and under captures
// and promotions). A game that starts with 6 men a side never leaves 6v6.
int g_side_a = 1 << 20, g_side_b = 1 << 20;                     // the limits of WvB, the larger first

int parse_pieces(std::string const& s)
{
        std::size_t const v = s.find('v');
        if (v == std::string::npos) return std::stoi(s);
        int const a = std::stoi(s.substr(0, v)), b = std::stoi(s.substr(v + 1));
        g_side_a = std::max(a, b); g_side_b = std::min(a, b);
        return a + b;
}

bool in_run(Material c) { return std::max(c.wp(), c.bp()) <= g_side_a && std::min(c.wp(), c.bp()) <= g_side_b; }

std::vector<Material> stored_materials_up_to(int n)
{
        std::vector<Material> out;
        for (Material const c : materials_up_to(n))
                if (stored(c) && in_run(c) && in_objective(c)) out.push_back(c);
        return out;
}

// plan: the jobs of a run to n pieces and their memory needs, and a summary as a comment. Piped or captured (the
// Snakefile, src/egdb_layout.py) it is a tab-separated table; on a terminal the same columns aligned, numbers
// right-aligned with thousands separators
void print_plan(std::vector<Material> const& mats)
{
        std::map<Material, std::vector<Material>> reads, readers;
        std::set<Material> const in(mats.begin(), mats.end());
        for (Material const c : mats)
                for (Material const m : successors_of(c))
                        if (in.contains(m)) { reads[c].push_back(m); readers[m].push_back(c); }
        constexpr std::size_t K = 9;
        std::array<std::string, K> const head{ "material", "per_side", "positions", "groups", "max_group", "rung0_mb", "rung1_mb", "reads", "read_by" };
        std::vector<std::pair<std::string, std::array<std::uint64_t, K - 1>>> rows;
        std::uint64_t total = 0, n_one = 0;
        for (Material const c : mats) {
                MemoryNeed const m = memory_need(c);
                rows.push_back({ probe_name(c), { m.slots, m.positions, m.groups, m.max_group, to_mb(m.rung0), to_mb(m.rung1), reads[c].size(), readers[c].size() } });
                total += std::uint64_t(sides(c)) * mat_index(c).size;
                n_one += one_sided(c);
        }
        bool const tty = stdout_is_terminal();
        auto const num = [&](std::uint64_t n) { return tty ? thousands(n) : std::to_string(n); };
        if (!tty) {
                std::cout << '#' << head[0];
                for (std::size_t k = 1; k < K; ++k) std::cout << '\t' << head[k];
                std::cout << '\n';
                for (auto const& [name, v] : rows) {
                        std::cout << name;
                        for (auto const x : v) std::cout << '\t' << x;
                        std::cout << '\n';
                }
        } else {
                std::array<std::size_t, K> w;
                for (std::size_t k = 0; k < K; ++k) w[k] = head[k].size();
                for (auto const& [name, v] : rows) {
                        w[0] = std::max(w[0], name.size());
                        for (std::size_t k = 1; k < K; ++k) w[k] = std::max(w[k], num(v[k - 1]).size());
                }
                std::cout << std::format("{:<{}}", head[0], w[0]);
                for (std::size_t k = 1; k < K; ++k) std::cout << std::format("  {:>{}}", head[k], w[k]);
                std::cout << '\n';
                for (auto const& [name, v] : rows) {
                        std::cout << std::format("{:<{}}", name, w[0]);
                        for (std::size_t k = 1; k < K; ++k) std::cout << std::format("  {:>{}}", num(v[k - 1]), w[k]);
                        std::cout << '\n';
                }
        }
        std::cout << "# jobs: " << mats.size() << " materials, " << num(total) << " positions (" << n_one << " materials are their own mirror image: White to move only)" << std::endl;
}

// dtm: every value equals egdb_6x6's DTM; dtc, dtz: the same wins and losses as egdb_6x6; all: every value equals its
// recomputation from the successors, and the wdl files the sign of the value
bool check_all(std::string const& dir, int n, int threads)
{
        g_dir = dir;
        open_store(dir, n);
        g_current = Material{ -1, -1, -1, -1 };
        g_frozen = true;
        build(n, threads, n);                                   // egdb_6x6, once for every material
        bool ok = true;
        std::uint64_t total = 0;
        for (Material const c : stored_materials_up_to(n)) {
                std::uint64_t checked = 0, bad_o = 0, bad_s = 0, bad_w = 0;
                for (auto const& g : loaded_groups_of(c))
                        for (std::uint64_t i = 0; i < g.P; ++i)
                                for (int s : { 0, 1 }) {
                                        Pos const p = g.pos(i, s);
                                        std::uint16_t const got = probe(p), o = lookup(p);
                                        std::uint16_t const expect = o == DRAW ? 0 : (o & 1) ? win(o) : loss(o);
                                        bool const o_ok = g_metric == Metric::dtm ? got == expect : wdl_of(got) == wdl_of(expect);
                                        if (!o_ok && bad_o++ < 3) std::cerr << "O " << fen_of(p) << " got " << got << " oracle " << show(o) << std::endl;
                                        std::uint16_t const sv = value_from_successors(p);
                                        if (sv != got && bad_s++ < 3) std::cerr << "S " << fen_of(p) << " stored " << got << " from successors " << sv << std::endl;
                                        if (probe_file_wdl(p) != wdl_of(got) && bad_w++ < 3) std::cerr << "W " << fen_of(p) << std::endl;
                                        ++checked;
                                }
                total += checked;
                std::cout << "check " << probe_name(c) << " " << metric_name() << ": " << checked << " positions, " << bad_o
                          << " differences from egdb_6x6, " << bad_s << " from the successors, " << bad_w << " in the .wdl file"
                          << std::endl;
                ok = ok && bad_o == 0 && bad_s == 0 && bad_w == 0;
        }
        std::cout << total << " positions; " << (ok ? "all materials check out" : "DIFFERENCES") << std::endl;
        return ok;
}

// thompson86 (one-sided, every material): d<m|c|z>W-wtm = the plies of a White-to-move win, d<m|c|z>L-btm = 1 + the
// plies of a Black-to-move loss; here both from the two-sided values, a material's mirror read as its mirror image
bool compare_thompson86(std::string const& dir, std::string const& dir86, int n)
{
        g_dir = dir;
        open_store(dir, n);
        g_current = Material{ -1, -1, -1, -1 };
        g_frozen = true;
        std::uint64_t checked = 0, bad = 0;
        for (Material const c : materials_up_to(n)) {
                MatIndex const& mi = mat_index(c);
                std::string const base = c.path(dir86) + "-d" + metric_name()[2];
                auto const open = [&](std::string const& path) {
                        auto f = MappedFile::open(path);
                        if (!f) { std::cerr << f.error() << std::endl; std::exit(1); }
                        if (f->size() != mi.size) { std::cerr << "wrong size " << path << std::endl; std::exit(1); }
                        return std::move(*f);
                };
                MappedFile const fw = open(base + "W-wtm"), fl = open(base + "L-btm");
                std::uint8_t const* const w = fw.data();
                std::uint8_t const* const l = fl.data();
                for (auto const& g : loaded_groups_of(c))
                        for (std::uint64_t i = 0; i < g.P; ++i) {
                                Pos const pw = g.pos(i, 0), pb = g.pos(i, 1);
                                std::uint16_t const vw = probe(pw), vb = probe(pb);
                                bool const dtm = g_metric == Metric::dtm;              // thompson86's bytes (dtm in moves)
                                int const ew = !is_win(vw) ? 0 : dtm ? (plies(vw) + 1) / 2 : plies(vw);
                                int const el = !is_loss(vb) ? 0 : dtm ? plies(vb) / 2 + 1 : plies(vb) + 1;
                                std::uint64_t const k = mi.index(pw);
                                if (w[k] != ew && bad++ < 3) std::cerr << "w " << fen_of(pw) << " thompson86 " << int(w[k]) << " tbgen " << vw << std::endl;
                                if (l[k] != el && bad++ < 3) std::cerr << "l " << fen_of(pb) << " thompson86 " << int(l[k]) << " tbgen " << vb << std::endl;
                                checked += 2;
                        }
        }
        std::cout << "thompson86: " << checked << " positions, " << bad << " differences" << std::endl;
        return bad == 0;
}

// a value in words
std::string show_value(std::uint16_t v)
{
        if (v == 0) return "draw";
        return std::string(is_win(v) ? "win" : "loss") + " in " + std::to_string(plies(v)) + " plies";
}

// ---------------------------------------------------------------- the probe files (layout A)
//
// Two probe files per material, written once by gen from the values in memory and read by the search, by the gens of
// the materials that lead into it, and by ver:
//   dtm/<name>.dtm   the dtm of each side to move (one sub-table for a material that is its own colour mirror): the depth
//                    index, 0 a draw, else 1 + the plies (even: a win, odd: a loss; the class is in the parity); Huffman
//                    codes on the pages
//   wdl/<name>.wdl   the outcome of each side to move, the same sub-tables, from the same values; fixed 12-bit codes
// Left out (don't-cares, filled with the value before them, so that runs extend): the positions where the side to move
// has a capture. Nothing else. The lookup: a position whose side to move has a capture is the best of its captures (into
// smaller materials, recursively); any other position is one read.
// Each file is in the format of syzygy_layouts/ (a header, a directory, the sub-tables as a RePair grammar over 4 KiB
// pages, CRC32C of the front part and of every page). The header's 32 spare bytes hold the tag "<rules> <board>
// <metric>", e.g. "international 6x6 dtm", which every reader checks. The last page is written whole (zeros after its data), and after
// it come 8 bytes, the XXH64 (seed 0) of every byte before them, little-endian (computed page by page; the same as
// xxhsum -H64 of the file without its last 8 bytes).

// the rules and the objective as the files' tag names them (the tag has at most 31 characters: with an objective other
// than the standard one, international is shortened to intl, e.g. "intl-breakthrough 6x6 dtm")
std::string rules_name() { return OBJECTIVE != Objective::standard ? std::string(CHECKERS ? "checkers" : "intl") + "-" + objective_name() : CHECKERS ? "checkers" : "international"; }
std::string probe_tag(std::string const& kind) { return rules_name() + " " + board_name() + " " + kind; }

// XXH64, seed 0, of n bytes, fed a page at a time
std::uint64_t xxh64_pages(std::uint8_t const* p, std::size_t n)
{
        boost::hash2::xxhash_64 h;
        for (std::size_t off = 0; off < n; off += 4096) h.update(p + off, std::min<std::size_t>(4096, n - off));
        return h.result();
}

// the bytes of a probe file (syzygy_layouts' format): the tag in the header, the XXH64 after the end
void seal_probe_file(std::vector<std::uint8_t>& bytes, std::string const& kind)
{
        sl::PackHeader h;
        std::memcpy(&h, bytes.data(), sizeof h);
        std::string const tag = probe_tag(kind);
        if (tag.size() >= sizeof h.unused) { std::cerr << "the tag " << tag << " does not fit the header" << std::endl; std::exit(1); }
        std::memset(h.unused, 0, sizeof h.unused);
        std::memcpy(h.unused, tag.data(), tag.size());
        bytes.resize(xstd::align_up(bytes.size(), std::size_t(4096)), 0);   // the last page whole: its CRC covers the zeros after its data
        h.file_bytes = bytes.size() + 8;
        std::memcpy(bytes.data(), &h, sizeof h);
        std::uint64_t const x = xxh64_pages(bytes.data(), bytes.size());
        std::uint8_t le[8];
        for (int k = 0; k < 8; ++k) le[k] = std::uint8_t(x >> (8 * k));
        bytes.insert(bytes.end(), le, le + 8);
}

std::uint32_t const g_pg_maxlen = std::getenv("EGDB_PG_MAXLEN") ? std::uint32_t(std::atoll(std::getenv("EGDB_PG_MAXLEN"))) : 4096;

// EGDB_REPAIR=ref: the grammars built as before pair_wide, by compress_wide_source on one thread (16 bits a position):
// the same files, for comparisons
bool const g_repair_ref = std::getenv("EGDB_REPAIR") && std::string(std::getenv("EGDB_REPAIR")) == "ref";

// A sub-table from its terminals (source: the terminal of each position of a range) and the value of each terminal:
// its RePair grammar (rpvf::pair_wide, on the run's threads, a byte per position), and for huff its canonical Huffman
// code (12-bit codes otherwise). A single value: a constant sub-table, no grammar.
sl::Packed pg_build(rpvf::RangeSource const& source, std::uint64_t positions, std::vector<std::uint16_t> const& value, bool huff, std::string const& name,
                    rpvf::PairStats& st)
{
        if (value.size() > 255) { std::cerr << name << ": more than 255 values" << std::endl; std::exit(1); }       // the pairing keeps a terminal in 8 bits
        sl::Source S;
        S.name = name; S.k = 0; S.tb_size = positions; S.block_bytes = 64;
        if (value.size() <= 1) { S.is_const = true; S.const_value = value.empty() ? 0 : value[0]; return sl::build<sl::LC0>(S, "const"); }
        unsigned const terminals = unsigned(value.size());
        std::uint32_t const min_count = huff ? 4 : 3;
        rpvf::WideGrammar gr;
        if (g_repair_ref) {
                rpvf::Source16 const src16 = [&](rpvf::Feed16 const& feed) {
                        std::vector<std::uint8_t> b(std::size_t(1) << 16);
                        std::vector<std::uint16_t> w(std::size_t(1) << 16);
                        for (std::uint64_t lo = 0; lo < positions; lo += b.size()) {
                                std::uint64_t const hi = std::min<std::uint64_t>(positions, lo + b.size());
                                source(lo, hi, b.data());
                                for (std::uint64_t i = 0; i < hi - lo; ++i) w[i] = b[i];
                                feed(w.data(), hi - lo);
                        }
                };
                std::array<std::uint16_t, 256> const unused{};
                std::vector<std::uint8_t> const g = rpvf::compress_wide_source(src16, positions, terminals, unused, ~std::uint64_t(0), "", g_pg_maxlen, min_count, 4095, &gr.seq);
                rpvf::Wide const w = rpvf::open_wide(g.data());
                gr.terminals = terminals;
                gr.left.assign(w.left, w.left + w.nsym); gr.right.assign(w.right, w.right + w.nsym);
                gr.length.assign(w.length, w.length + w.nsym); gr.uniform.assign(w.uniform, w.uniform + w.nsym);
        } else gr = rpvf::pair_wide(source, positions, terminals, g_pg_maxlen, min_count, 4095, g_threads, &st);
        std::vector<std::uint16_t>& fin = gr.seq;
        rpvf::Wide const w = gr.view();
        // the symbols as they will be numbered: as they are, or by code length, the longest first, then those without a code
        std::vector<unsigned> order(w.nsym);
        for (unsigned s = 0; s < w.nsym; ++s) order[s] = s;
        if (huff) {
                rpvf::Canon const C = rpvf::canonical(w, fin);
                std::stable_sort(order.begin(), order.end(), [&](unsigned a, unsigned b) { return (C.len[a] ? C.len[a] : -1) > (C.len[b] ? C.len[b] : -1); });
                std::array<std::uint64_t, 40> count{}, first{};
                S.h.min_len = C.min_len; S.h.max_len = C.max_len;
                for (unsigned s = 0; s < w.nsym; ++s) if (C.len[s]) ++count[std::size_t(C.len[s])];
                std::uint16_t at = 0;
                for (int l = C.max_len; l >= C.min_len; --l) { S.h.offset[l] = at; at = std::uint16_t(at + count[std::size_t(l)]); }
                for (int l = C.max_len; l > C.min_len; --l) first[std::size_t(l - 1)] = (first[std::size_t(l)] + count[std::size_t(l)]) >> 1;
                for (int l = C.min_len; l <= C.max_len; ++l) S.h.base[l] = first[std::size_t(l)] << (64 - l);
        }
        std::vector<std::uint16_t> renum(w.nsym), left(w.nsym), right(w.nsym), val(w.nsym, 0xffff);
        for (unsigned k = 0; k < w.nsym; ++k) renum[order[k]] = std::uint16_t(k);
        for (unsigned s = 0; s < w.nsym; ++s) {
                unsigned const k = renum[s];
                if (w.length[s] == 1) { left[k] = right[k] = std::uint16_t(k); val[k] = value[w.uniform[s]]; }
                else { left[k] = renum[w.left[s]]; right[k] = renum[w.right[s]]; }
        }
        std::vector<std::uint8_t> const pat = sl::sympat_of12(left, right, val);
        S.g = sl::grammar_from_sympat(pat.data(), w.nsym);
        for (std::uint16_t& x : fin) x = renum[x];                    // in place: no second copy of the sequence
        S.seq = std::move(fin);
        return huff ? sl::build<sl::LB64>(S, "h") : sl::build<sl::LC0>(S, "12");
}

void write_bytes(std::string const& path, std::vector<std::uint8_t> const& bytes)
{
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        sl::write_file(path + ".part", bytes.data(), bytes.size());
        std::filesystem::rename(path + ".part", path);
}

// The write log: a line per sub-table as its grammar is built (the file, the side to move, the slots, the capture
// positions left out, the values that occur, the sub-table's bytes, bits per slot and slots per byte, the time), then a line
// for the files (the same of both sides: the capture positions count, so the full file, .dtm and .wdl compare)
char const* const file_kind[3] = { "full", "dtm", "wdl" };
// positions per byte: two decimals below 100, else whole with thousands separators (a constant sub-table: millions)
std::string per_byte(std::uint64_t positions, std::uint64_t bytes)
{
        double const r = double(positions) / double(std::max<std::uint64_t>(bytes, 1));
        return r < 100 ? std::format("{:.2f}", r) : thousands(std::uint64_t(r + 0.5));
}
void write_log_head()
{
        std::printf("%-19s %5s %4s %15s %15s %6s %15s %8s %9s %10s %13s\n", "date       time", "file", "stm", "slots", "captures", "values", "bytes", "bits/pos", "pos/byte", "s", "pos/s");
        std::fflush(stdout);
}

// a sub-table of file k (0 full, 1 dtm, 2 wdl) for side s from its terminals (source) and their values; logged
void sub_table(Material c, int k, int s, rpvf::RangeSource const& source, std::uint64_t left_out, std::vector<std::uint16_t> const& value, SubTables& out)
{
        std::uint64_t const size = mat_index(c).size;
        auto const t = std::chrono::steady_clock::now();
        rpvf::PairStats st;
        sl::Packed& p = out.t[std::size_t(k)][std::size_t(s)];          // its slot (sub_tables_of: one per side to move)
        p = pg_build(source, size, value, k != 2, probe_name(c), st);
        double const sec = seconds_since(t);
        std::uint64_t const bytes = p.dat.size() + p.gra.size() + p.huf.size() + 8 * (p.pri.size() + p.top.size());
        std::printf("%s %5s %4s %15s %15s %6zu %15s %8.3f %9s %10.3f %13s\n", rtb::date_time().c_str(), file_kind[k], s ? "B" : "W", thousands(size).c_str(),
                    k == 0 ? "-" : thousands(left_out).c_str(), value.size(), thousands(bytes).c_str(), 8.0 * double(bytes) / double(std::max<std::uint64_t>(size, 1)),
                    per_byte(size, bytes).c_str(), sec,
                    thousands(std::uint64_t(double(size) / std::max(sec, 1e-6))).c_str());
        std::fflush(stdout);
}

// the sub-tables of file k for both sides to move: build(s) for side s, in turn. Their slots are made first, so that
// each build fills its own
template<class Build>
void sub_tables_of(Material c, int k, SubTables& out, Build const& build)
{
        int const ns = sides(c);
        out.t[std::size_t(k)].resize(std::size_t(ns));
        for (int s = 0; s < ns; ++s) build(s);
}

// The sub-tables of the probe files of material c from its values: value(s, i), the value of slot i with side s to move;
// the .dtm's (White then Black to move), then the .wdl's. No checks: ver checks the probe files.
template<class Value, class ExecutionPolicy>
void probe_sub_tables(Material c, Value const& value, ExecutionPolicy const& policy, SubTables& out)
{
        MatIndex const& mi = mat_index(c);
        std::uint64_t const size = mi.size;
        int const ns = sides(c);
        // the don't-cares, a bit per slot; the depth indices and outcomes that occur; the first stored slot
        std::array<std::vector<std::uint64_t>, 2> dc;
        std::array<std::atomic<std::uint64_t>, 64> seen_d{};
        std::atomic<std::uint64_t> seen_w{ 0 };
        std::array<std::atomic<std::uint64_t>, 2> left{}, first{ size, size };
        for (int s = 0; s < ns; ++s) {
                dc[std::size_t(s)].assign((size + 63) / 64, 0);
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {             // blocks of whole words
                        std::array<std::uint64_t, 64> sd{};
                        std::uint64_t sw = 0, n = 0, f = size;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                if (has_capture(p)) { dc[std::size_t(s)][i >> 6] |= std::uint64_t(1) << (i & 63); ++n; continue; }
                                std::uint16_t const v = value(s, i);
                                int const d = to_depth(Metric::dtm, v);
                                if (d > 4095) { std::cerr << probe_name(c) << ": a depth beyond 12 bits" << std::endl; std::exit(1); }
                                sd[std::size_t(d) >> 6] |= std::uint64_t(1) << (d & 63);
                                sw |= std::uint64_t(1) << wdl_of(v);
                                f = std::min(f, i);
                        }
                        for (std::size_t k = 0; k < 64; ++k) if (sd[k]) seen_d[k].fetch_or(sd[k], std::memory_order_relaxed);
                        seen_w.fetch_or(sw, std::memory_order_relaxed);
                        left[std::size_t(s)].fetch_add(n, std::memory_order_relaxed);
                        for (std::uint64_t cur = first[std::size_t(s)].load(); f < cur && !first[std::size_t(s)].compare_exchange_weak(cur, f);) {}
                });
        }
        out.left_out = left[0].load() + left[1].load();
        // the terminals: the values that occur, in increasing order
        std::vector<std::uint16_t> dval, wval;
        std::vector<std::uint16_t> drank(4096, 0), wrank(4, 0);
        for (unsigned d = 0; d < 4096; ++d) if (seen_d[d >> 6].load() >> (d & 63) & 1) { drank[d] = std::uint16_t(dval.size()); dval.push_back(std::uint16_t(d)); }
        for (unsigned r = 0; r < 4; ++r) if (seen_w.load() >> r & 1) { wrank[r] = std::uint16_t(wval.size()); wval.push_back(std::uint16_t(r)); }
        // a source of the terminals of side s: f(v) the terminal of a value; a don't-care repeats the terminal of the
        // last stored slot before it (before the first stored slot: that slot's)
        auto const source = [&](int s, auto const& f) {
                return [&, s, f](std::uint64_t lo, std::uint64_t hi, std::uint8_t* out) {
                        std::uint64_t const* const bits = dc[std::size_t(s)].data();
                        std::uint64_t const f0 = first[std::size_t(s)].load();
                        std::uint64_t j = size;                 // the last stored slot before lo (size: none)
                        if (lo > 0) {
                                std::uint64_t w = (lo - 1) >> 6;
                                unsigned const b = unsigned((lo - 1) & 63);
                                std::uint64_t x = ~bits[w] & (b == 63 ? ~std::uint64_t(0) : (std::uint64_t(1) << (b + 1)) - 1);
                                while (x == 0 && w > 0) x = ~bits[--w];
                                if (x) j = w * 64 + 63 - std::uint64_t(std::countl_zero(x));
                        }
                        std::uint8_t prev = j < size ? std::uint8_t(f(value(s, j))) : f0 < size ? std::uint8_t(f(value(s, f0))) : 0;
                        for (std::uint64_t i = lo; i < hi; ++i) {
                                if (!(bits[i >> 6] >> (i & 63) & 1)) prev = std::uint8_t(f(value(s, i)));
                                out[i - lo] = prev;
                        }
                };
        };
        auto const dterm = [&](std::uint16_t v) { return drank[std::size_t(to_depth(Metric::dtm, v))]; };
        auto const wterm = [&](std::uint16_t v) { return wrank[wdl_of(v)]; };
        // the .dtm's, then the .wdl's
        sub_tables_of(c, 1, out, [&](int s) { sub_table(c, 1, s, source(s, dterm), left[std::size_t(s)].load(), dval, out); });
        sub_tables_of(c, 2, out, [&](int s) { sub_table(c, 2, s, source(s, wterm), left[std::size_t(s)].load(), wval, out); });
}

// the sub-tables of the full file of material c, full/<name>.full: the depth index of every slot, the capture
// positions too (no don't-cares), in the format of the .dtm (Huffman codes on the pages); White then Black to move
template<class Value>
void full_sub_tables(Material c, Value const& value, SubTables& out)
{
        std::uint64_t const size = mat_index(c).size;
        int const ns = sides(c);
        std::vector<bool> seen(4096, false);
        for (int s = 0; s < ns; ++s)
                for (std::uint64_t i = 0; i < size; ++i) {
                        int const d = to_depth(Metric::dtm, value(s, i));
                        if (d > 4095) { std::cerr << probe_name(c) << ": a depth beyond 12 bits" << std::endl; std::exit(1); }
                        seen[std::size_t(d)] = true;
                }
        std::vector<std::uint16_t> dval, drank(4096, 0);
        for (unsigned d = 0; d < 4096; ++d) if (seen[d]) { drank[d] = std::uint16_t(dval.size()); dval.push_back(std::uint16_t(d)); }
        sub_tables_of(c, 0, out, [&](int s) {
                auto const source = [&, s](std::uint64_t lo, std::uint64_t hi, std::uint8_t* out_) {
                        for (std::uint64_t i = lo; i < hi; ++i) out_[i - lo] = std::uint8_t(drank[std::size_t(to_depth(Metric::dtm, value(s, i)))]);
                };
                sub_table(c, 0, s, source, 0, dval, out);
        });
}

// the files of material c from their sub-tables (those built): each the sub-tables concatenated (syzygy_layouts' pack),
// the tag in the header, the XXH64 after the end (seal_probe_file); written to <path>.part, then renamed. A line in the log
FileBytes write_files(std::string const& dir, Material c, SubTables const& st)
{
        auto const t = std::chrono::steady_clock::now();
        FileBytes out;
        std::string what;
        for (int k = 0; k < 3; ++k) {
                auto const& tk = st.t[std::size_t(k)];
                if (tk.empty()) continue;
                std::vector<sl::PackItem> items;
                for (std::size_t s = 0; s < tk.size(); ++s) items.push_back({ std::uint32_t(k == 2 ? 0 : 1), std::uint32_t(s), &tk[s] });
                std::vector<std::uint8_t> bytes = sl::pack(items);
                seal_probe_file(bytes, file_kind[k]);
                write_bytes(probe_path(dir, c, file_kind[k]), bytes);
                out.bytes[std::size_t(k)] = bytes.size();
                what += std::string(what.empty() ? "" : ", ") + file_kind[k] + "/" + probe_name(c) + "." + file_kind[k] + " " + thousands(bytes.size()) + " bytes ("
                        + std::format("{:.3f}", 8.0 * double(bytes.size()) / double(std::max<std::uint64_t>(tk.size() * mat_index(c).size, 1))) + " bits/pos, "
                        + per_byte(tk.size() * mat_index(c).size, bytes.size()) + " pos/byte)";
        }
        std::printf("%s files: %s (the sub-tables concatenated, tagged, XXH64 at the end), %s\n", rtb::date_time().c_str(), what.c_str(), duration(seconds_since(t)).c_str());
        std::fflush(stdout);
        return out;
}

// ---- reading the probe files

// A finished material in memory (flatten_inputs): the depth index of every slot, a byte each, or two where a depth is
// beyond a byte (escape values in the file). The file leaves out the capture positions (their value is the best of their
// captures, recursively); here such a slot gets its value the first time it is looked up, and a bit says it has one, so
// that every capture position is resolved once. Concurrent lookups write the same value (relaxed stores, the bit with
// release after the value)
struct FlatTable {
        std::vector<std::uint8_t> v8;
        std::vector<std::uint16_t> v16;
        std::vector<std::uint64_t> known;                       // a bit per slot: a capture position's value is in place
        int at(std::uint64_t i) const { return v16.empty() ? v8[i] : v16[i]; }
        std::uint64_t bytes() const { return v8.size() + 2 * v16.size() + 8 * known.size(); }
        bool memo_get(std::uint64_t i, int& d) const
        {
                if (!(std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(known[i >> 6])).load(std::memory_order_acquire) >> (i & 63) & 1)) return false;
                d = v16.empty() ? int(std::atomic_ref<std::uint8_t>(const_cast<std::uint8_t&>(v8[i])).load(std::memory_order_relaxed))
                                : int(std::atomic_ref<std::uint16_t>(const_cast<std::uint16_t&>(v16[i])).load(std::memory_order_relaxed));
                return true;
        }
        void memo_put(std::uint64_t i, int d)
        {
                if (v16.empty()) {
                        if (d > 254) return;                    // beyond a byte: not kept, resolved again next time
                        std::atomic_ref<std::uint8_t>(v8[i]).store(std::uint8_t(d), std::memory_order_relaxed);
                }
                else std::atomic_ref<std::uint16_t>(v16[i]).store(std::uint16_t(d), std::memory_order_relaxed);
                std::atomic_ref<std::uint64_t>(known[i >> 6]).fetch_or(std::uint64_t(1) << (i & 63), std::memory_order_release);
        }
};
struct ProbeFile { sl::Package K; std::array<sl::Table const*, 2> side{}; mutable std::array<FlatTable, 2> flat; bool in_memory = false; };
std::map<std::pair<Material, int>, ProbeFile> g_files;          // (material, 0: .dtm, 1: .wdl); opened before the passes, then only read

// open one probe file of a stored material (once): its tag, its sub-tables, their sizes
bool open_probe_file(std::string const& dir, Material m, std::string const& kind, std::string* why)
{
        int const k = kind == "wdl" ? 1 : kind == "full" ? 2 : 0;
        if (g_files.contains({ m, k })) return true;
        std::string const path = probe_path(dir, m, kind);
        if (g_frozen) { std::cerr << "not opened before the passes: " << path << std::endl; std::abort(); }
        if (!std::filesystem::exists(path)) { *why = "missing " + path; return false; }
        ProbeFile& f = g_files[{ m, k }];
        auto const fail = [&](std::string const& w) { *why = w; g_files.erase({ m, k }); return false; };
        if (!sl::open_package(path, f.K, why)) return fail(*why);
        sl::PackHeader h;
        std::memcpy(&h, f.K.base, sizeof h);
        std::string const tag(reinterpret_cast<char const*>(h.unused), ::strnlen(reinterpret_cast<char const*>(h.unused), sizeof h.unused));
        if (tag != probe_tag(kind)) return fail(path + ": a file for \"" + tag + "\", not \"" + probe_tag(kind) + "\"");
        for (sl::Table& t : f.K.tables) { t.len = t.g.len.data(); t.left = t.g.left.data(); t.right = t.g.right.data(); t.val = t.g.val.data(); t.val12 = t.g.val12.data(); }
        for (std::size_t i = 0; i < f.K.dir.size(); ++i) {
                sl::PackEntry const& e = f.K.dir[i];
                if (e.kind != std::uint32_t(k == 1 ? 0 : 1) || e.side >= std::uint32_t(sides(m)) || f.side[e.side]) return fail(path + ": an unexpected sub-table");
                if (!e.is_const && e.positions != mat_index(m).size) return fail(path + ": a sub-table of the wrong size");
                f.side[e.side] = &f.K.tables[i];
        }
        for (int s = 0; s < sides(m); ++s) if (!f.side[std::size_t(s)]) return fail(path + ": a side is missing");
        return true;
}

// the .dtm files of every material a build or a ver of c can reach: the materials its moves lead into, and theirs (a
// capture position is resolved through its captures). Also fills the index memo, so that the passes only read
void open_inputs(std::string const& dir, Material c)
{
        mat_index(c);
        mat_index(mirror_of(c));
        if (g_full) {                                           // the full files of the materials one move leads into, nothing else
                for (Material const m : successors_of(c)) {
                        mat_index(m);
                        mat_index(mirror_of(m));
                        std::string why;
                        if (!open_probe_file(dir, m, "full", &why)) { std::cerr << why << std::endl; std::exit(1); }
                }
                return;
        }
        std::vector<Material> todo = successors_of(c);
        std::set<Material> done;
        while (!todo.empty()) {
                Material const m = todo.back();
                todo.pop_back();
                if (!done.insert(m).second) continue;
                mat_index(m);
                mat_index(mirror_of(m));
                std::string why;
                if (!open_probe_file(dir, m, "dtm", &why)) { std::cerr << why << std::endl; std::exit(1); }
                for (Material const n : successors_of(m)) todo.push_back(n);
        }
}

sl::Table const& probe_table(Material m, int kind, int stm)
{
        auto it = g_files.find({ m, kind });
        if (it == g_files.end()) { std::cerr << "not opened before the passes: " << probe_name(m) << (kind ? " wdl" : " dtm") << std::endl; std::abort(); }
        return *it->second.side[std::size_t(stm)];
}

// the value of a position of a finished material from its .dtm file: the best of its captures if the side to move has
// one, else one read. p: p0 as stored (build_pos), in material m
std::uint16_t probe_file_value(Pos const& p0, Pos const& p, Material m)
{
        if (g_full) {                                           // one read, whatever the position
                sl::Table const& T = probe_table(m, 2, p.stm);
                return from_depth(Metric::dtm, T.fn(T, mat_index(m).index(p)), 0);
        }
        auto it = g_files.find({ m, 0 });
        if (it == g_files.end()) { std::cerr << "not opened before the passes: " << probe_name(m) << " dtm" << std::endl; std::abort(); }
        ProbeFile const& f = it->second;
        if (f.in_memory) {
                FlatTable& F = f.flat[std::size_t(p.stm)];
                std::uint64_t const i = mat_index(m).index(p);
                if (!has_capture(p0)) return from_depth(Metric::dtm, F.at(i), 0);
                int d;
                if (F.memo_get(i, d)) return from_depth(Metric::dtm, d, 0);
                std::uint16_t const v = value_from_successors(p0);
                F.memo_put(i, to_depth(Metric::dtm, v));
                return v;
        }
        if (has_capture(p0)) return value_from_successors(p0);         // every move is a capture, into smaller materials
        sl::Table const& T = *f.side[std::size_t(p.stm)];
        return from_depth(Metric::dtm, T.fn(T, mat_index(m).index(p)), 0);
}

// The .dtm files opened by open_inputs (all but c's own), decoded into memory (for the command full, which resolves every
// capture position of a finished material through them; EGDB_FLAT=0: not; EGDB_FLAT_MB=n:
// at most n MB, the materials with the fewest pieces first; the others are read from their files). All the sub-tables
// are decoded side by side; the capture positions get their values as they are looked up (FlatTable)
template<class ExecutionPolicy>
void flatten_inputs(Material c, ExecutionPolicy const& policy)
{
        if (char const* e = std::getenv("EGDB_FLAT"); e && *e == '0') return;
        auto const t0 = std::chrono::steady_clock::now();
        std::uint64_t const budget = std::getenv("EGDB_FLAT_MB") ? std::stoull(std::getenv("EGDB_FLAT_MB")) << 20 : ~std::uint64_t(0);
        std::vector<Material> ms;
        for (auto const& [k, f] : g_files) if (k.second == 0 && k.first != c && !f.in_memory) ms.push_back(k.first);
        std::ranges::stable_sort(ms, {}, [](Material m) { return m.pieces(); });
        std::uint64_t total = 0;
        std::size_t n = 0;
        for (; n < ms.size(); ++n) {
                std::uint64_t const sz = mat_index(ms[n]).size;  // a byte per slot (two only beyond a byte) and a bit (known)
                std::uint64_t const b = std::uint64_t(sides(ms[n])) * (sz + (sz + 63) / 64 * 8);
                if (total + b > budget) break;
                total += b;
        }
        std::size_t const opened = ms.size();
        ms.resize(n);
        std::vector<std::pair<Material, int>> subs;
        for (Material const m : ms) for (int s = 0; s < sides(m); ++s) subs.emplace_back(m, s);
        std::atomic<bool> failed{ false };
        std::for_each(policy, subs.begin(), subs.end(), [&](std::pair<Material, int> const& ms_) {
                auto const [m, s] = ms_;
                ProbeFile& f = g_files.find({ m, 0 })->second;
                sl::Table const& T = *f.side[std::size_t(s)];
                FlatTable& F = f.flat[std::size_t(s)];
                std::uint64_t const size = mat_index(m).size;
                std::string why;
                bool wide = false;
                if (!T.is_const)
                        for (std::size_t k = 0; k < T.g.val12.size(); ++k) wide |= T.g.val12[k] != 0xffff && T.g.val12[k] > 254;
                if (T.is_const && T.const_value <= 254) F.v8.assign(size, std::uint8_t(T.const_value));
                else if (T.is_const) F.v16.assign(size, std::uint16_t(T.const_value));
                else if (!wide) {
                        if (!sl::decode_all(T, F.v8, &why) || F.v8.size() != size) { std::cerr << probe_name(m) << ": " << why << std::endl; failed = true; }
                }
                else {                                          // beyond a byte: one at a time
                        F.v16.resize(size);
                        for (std::uint64_t i = 0; i < size; ++i) F.v16[i] = std::uint16_t(T.fn(T, i));
                }
        });
        if (failed) std::exit(1);
        double const t_decode = seconds_since(t0);
        for (Material const m : ms) {
                ProbeFile& f = g_files.find({ m, 0 })->second;
                for (int s = 0; s < sides(m); ++s) f.flat[std::size_t(s)].known.assign((mat_index(m).size + 63) / 64, 0);
                f.in_memory = true;
        }
        std::uint64_t bytes = 0;
        for (Material const m : ms) for (auto const& F : g_files.find({ m, 0 })->second.flat) bytes += F.bytes();
        std::cout << "inputs in memory: " << ms.size() << " of " << opened << " materials, " << thousands(bytes >> 20) << " MB, decoded in " << duration(t_decode) << std::endl;
}

// win, draw or loss from the .wdl files (the search's lookup): the best of the captures, or one read
std::uint8_t probe_file_wdl(Pos const& p0)
{
        if ((p0.m[p0.stm] | p0.k[p0.stm]).empty()) return wdl_of(no_move_value());
        if (has_capture(p0)) {
                bool won = false, drawn = false;
                for_each_move(pad_pos(p0), [&](MoveRef const& m) {
                        Move const mv = to_move(p0, m);
                        std::uint8_t const r = wins_at_once(p0, mv) ? std::uint8_t(WDL_LOSS) : probe_file_wdl(mv.next);
                        won |= r == WDL_LOSS;
                        drawn |= r == WDL_DRAW;
                        return !won;
                });
                return won ? WDL_WIN : drawn ? WDL_DRAW : WDL_LOSS;
        }
        Pos const p = build_pos(p0);
        Material const m = material_of(p);
        sl::Table const& T = probe_table(m, 1, p.stm);
        return std::uint8_t(T.fn(T, mat_index(m).index(p)));
}

// every value of a sub-table, front to back, by its pages (their CRCs checked); values beyond a byte one at a time
bool decode_sub_table(sl::Table const& T, std::uint64_t size, std::vector<std::uint16_t>& out, std::string* why)
{
        out.assign(size, 0);
        if (T.is_const) { std::fill(out.begin(), out.end(), std::uint16_t(T.const_value)); return true; }
        if (T.positions != size) { *why = "a sub-table of the wrong size"; return false; }
        bool wide = false;
        for (std::size_t s = 0; s < T.g.val12.size(); ++s) wide |= T.g.val12[s] != 0xffff && T.g.val12[s] > 254;
        if (wide) {                                             // values beyond a byte: one at a time
                for (std::uint64_t i = 0; i < size; ++i) out[i] = std::uint16_t(T.fn(T, i));
                return true;
        }
        std::vector<std::uint8_t> v;
        if (!sl::decode_all(T, v, why)) return false;
        if (v.size() != size) { *why = "a sub-table of the wrong size"; return false; }
        std::copy(v.begin(), v.end(), out.begin());
        return true;
}

// tbver <dir> wp bp wm bm (the program tbver, Ronald's rtbver): ver of a material's probe files. Its values are
// rebuilt from its .dtm file alone, as the search sees them (a position whose side to move has a capture: the best of
// its captures, into the other materials, read from their .dtm files), and then every position of both sides is checked:
// its value equals the best of its moves, and where the .wdl stores an outcome it is the outcome of that value. A
// material's ver needs only finished probe files; the Snakefile runs it after the vers of the materials its moves lead
// into. EGDB_TBVER_FAULT=k changes one stored depth (the first win or loss from slot k on, by two plies) before the check,
// to test it.
template<class ExecutionPolicy>
bool tbver_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        std::uint64_t const size = mi.size;
        int const ns = sides(c);
        open_inputs(dir, c);
        std::string why;
        if (!open_probe_file(dir, c, "dtm", &why) || !open_probe_file(dir, c, "wdl", &why)) { std::cerr << why << std::endl; return false; }
        g_current = c;
        g_frozen = true;
        ByteSink sink(c, mi);
        g_sink = &sink;
        std::atomic<std::uint64_t> n_stored{ 0 }, n_capture{ 0 }, bad_w{ 0 }, checked{ 0 }, bad_s{ 0 };
        std::array<std::vector<std::uint64_t>, 2> cap;                 // the capture positions, a bit per slot
        for (int s = 0; s < ns; ++s) {
                std::vector<std::uint16_t> d, w;
                if (!decode_sub_table(probe_table(c, 0, s), size, d, &why) || !decode_sub_table(probe_table(c, 1, s), size, w, &why)) {
                        std::cerr << probe_name(c) << ": " << why << std::endl; return false;
                }
                if (char const* f = std::getenv("EGDB_TBVER_FAULT"); f && s == 0)       // a test of the check: one stored depth two plies longer
                        for (std::uint64_t k = 0; k < size; ++k) {
                                std::uint64_t const i = (std::stoull(f) + k) % size;
                                Pos p;
                                mi.pos(i, s, p);
                                if (has_capture(p) || d[i] == 0) continue;
                                d[i] = std::uint16_t(d[i] + 2);
                                std::cerr << "tbver: EGDB_TBVER_FAULT: the stored depth of slot " << i << " of side " << s << " changed" << std::endl;
                                break;
                        }
                cap[std::size_t(s)].assign((size + 63) / 64, 0);
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {         // blocks of whole words
                        std::uint64_t ns_ = 0, nc = 0, bw = 0;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                if (has_capture(p)) { cap[std::size_t(s)][i >> 6] |= std::uint64_t(1) << (i & 63); ++nc; continue; }
                                std::uint16_t const v = from_depth(Metric::dtm, d[i], 0);
                                sink.put_slot(s, i, v);
                                ++ns_;
                                if (w[i] != wdl_of(v) && bw++ < 3) std::cerr << "W " << fen_of(p) << " .wdl " << w[i] << " .dtm " << show_value(v) << std::endl;
                        }
                        n_stored += ns_; n_capture += nc; bad_w += bw;
                });
        }
        // the capture positions: their moves lead into the other materials only
        for (int s = 0; s < ns; ++s)
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        for (std::uint64_t i = a; i < b; ++i) {
                                if (!(cap[std::size_t(s)][i >> 6] >> (i & 63) & 1)) continue;
                                Pos p;
                                mi.pos(i, s, p);
                                sink.put_slot(s, i, value_from_successors(p));
                        }
                });
        // the check: every position of both sides to move against its moves
        for (int s : { 0, 1 })
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        std::uint64_t n = 0, bs = 0;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                std::uint16_t const v = probe(p), sv = value_from_successors(p);
                                if (v != sv && bs++ < 3) std::cerr << "S " << fen_of(p) << " .dtm " << show_value(v) << " from its moves " << show_value(sv) << std::endl;
                                ++n;
                        }
                        checked += n; bad_s += bs;
                });
        g_frozen = false;
        g_sink = nullptr;
        bool const ok = bad_s == 0 && bad_w == 0 && !sink.beyond();
        std::cout << "tbver " << probe_name(c) << " dtm: " << thousands(checked.load()) << " positions checked against their moves (stored " << thousands(n_stored.load()) << ", captures "
                  << thousands(n_capture.load()) << (ns == 1 ? ", one side: the other its mirror image" : "") << "), " << thousands(bad_s.load()) << " differ from their moves, "
                  << thousands(bad_w.load()) << " stored outcomes differ from the .wdl, " << duration(seconds_since(t0)) << ", peak RSS " << thousands(peak_rss_mb()) << " MB"
                  << (ok ? ", ok" : ", DIFFERENCES") << std::endl;
        return ok;
}

// check <dir> <name>: the integrity of a material's two probe files, without its values (a database project's ctest):
// each file's size against its header, the XXH64 at the end against its bytes, the tag (rules, objective, board, kind),
// and the package's structure as a probe opens it. 0 both sound, 1 damaged or only one there, 77 neither (not built yet)
int check_material(std::string const& dir, std::string const& name)
{
        int np = 0, wp = 0, bp = 0, wm = 0, bm = 0;
        if (std::sscanf(name.c_str(), "%d-%d-%d-%d-%d", &np, &wp, &bp, &wm, &bm) != 5 || np != wp + bp || wm > wp || bm > bp || wm < 0 || bm < 0) {
                std::cerr << "check: not a material name (np-wp-bp-wm-bm): " << name << std::endl;
                return 2;
        }
        Material const m{ wm, wp - wm, bm, bp - bm };
        if (!stored(m) || probe_name(m) != name) { std::cerr << "check: " << name << " is not a stored material of this board" << std::endl; return 2; }
        bool const has_dtm = std::filesystem::exists(probe_path(dir, m, "dtm")), has_wdl = std::filesystem::exists(probe_path(dir, m, "wdl"));
        if (!has_dtm && !has_wdl) { std::cout << "check " << name << ": not built" << std::endl; return 77; }
        bool ok = true;
        for (std::string const kind : { "dtm", "wdl" }) {
                std::string const path = probe_path(dir, m, kind);
                std::ifstream in(path, std::ios::binary);
                if (!in) { std::cout << "check " << name << ": " << path << " missing" << std::endl; ok = false; continue; }
                std::vector<std::uint8_t> const bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                sl::PackHeader h{};
                if (bytes.size() < sizeof h + 8) { std::cout << "check " << name << ": " << path << " too short" << std::endl; ok = false; continue; }
                std::memcpy(&h, bytes.data(), sizeof h);
                std::uint64_t trailer = 0;
                for (int k = 0; k < 8; ++k) trailer |= std::uint64_t(bytes[bytes.size() - 8 + std::size_t(k)]) << (8 * k);
                std::uint64_t const x = xxh64_pages(bytes.data(), bytes.size() - 8);
                std::string why;
                if (h.file_bytes != bytes.size()) why = std::format("{} bytes, the header says {}", bytes.size(), h.file_bytes);
                else if (x != trailer) why = std::format("XXH64 {:016x}, the file ends with {:016x}", x, trailer);
                else if (!open_probe_file(dir, m, kind, &why)) {}
                else why.clear();
                if (!why.empty()) { std::cout << "check " << name << ": " << path << ": " << why << std::endl; ok = false; continue; }
                std::cout << "check " << name << ": " << kind << " ok, " << thousands(bytes.size()) << " bytes, XXH64 " << std::format("{:016x}", x) << std::endl;
        }
        return ok ? 0 : 1;
}

// ver of material c with the full files (the default; EGDB_FULL=0: tbver_material). (1) The successor check: c's values read from its full file
// (full/<name>.full, every position), and every position of both sides to move, the capture positions too, against its
// moves: into c from those values, into the other materials from their full files (one read each, verified by their own
// vers). (2) The final files: at every position without a capture, the .dtm holds the full file's depth index and the
// .wdl its outcome (a comparison, no moves: the search resolves a capture position through its captures, into smaller
// materials whose final files equal their full files in the same way, so by induction it finds the full file's value).
// EGDB_TBVER_FAULT=k changes one depth of the full file (the first win or loss from slot k on, by two plies; with
// EGDB_TBVER_FAULT_CAPTURE=1 at a capture position) before the checks, to test them.
template<class ExecutionPolicy>
bool tbver_full_material(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        if (!stored(c)) { std::cerr << probe_name(c) << " is the mirror of a stored material" << std::endl; return false; }
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        std::uint64_t const size = mi.size;
        int const ns = sides(c);
        open_inputs(dir, c);                                    // g_full: the full files of the materials one move leads into
        std::string why;
        if (!open_probe_file(dir, c, "full", &why) || !open_probe_file(dir, c, "dtm", &why) || !open_probe_file(dir, c, "wdl", &why)) { std::cerr << why << std::endl; return false; }
        g_current = c;
        g_frozen = true;
        ByteSink sink(c, mi);
        g_sink = &sink;
        std::atomic<std::uint64_t> bad_s{ 0 }, bad_d{ 0 }, bad_w{ 0 }, checked{ 0 }, compared{ 0 };
        // c's values from its full file
        std::array<std::vector<std::uint16_t>, 2> full;
        for (int s = 0; s < ns; ++s) {
                std::vector<std::uint16_t>& f = full[std::size_t(s)];
                if (!decode_sub_table(probe_table(c, 2, s), size, f, &why)) { std::cerr << probe_name(c) << " full: " << why << std::endl; return false; }
                if (char const* e = std::getenv("EGDB_TBVER_FAULT"); e && s == 0) {
                        bool const at_capture = std::getenv("EGDB_TBVER_FAULT_CAPTURE") && *std::getenv("EGDB_TBVER_FAULT_CAPTURE") == '1';
                        for (std::uint64_t k = 0; k < size; ++k) {
                                std::uint64_t const i = (std::stoull(e) + k) % size;
                                Pos p;
                                mi.pos(i, s, p);
                                if (has_capture(p) != at_capture || f[i] == 0) continue;
                                f[i] = std::uint16_t(f[i] + 2);
                                std::cerr << "tbver: EGDB_TBVER_FAULT: the full file's depth of slot " << i << " of side " << s << (at_capture ? " (a capture position)" : "") << " changed" << std::endl;
                                break;
                        }
                }
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        for (std::uint64_t i = a; i < b; ++i) sink.put_slot(s, i, from_depth(Metric::dtm, f[i], 0));
                });
        }
        auto const t1 = std::chrono::steady_clock::now();
        // (1) every position of both sides to move against its moves
        for (int s : { 0, 1 })
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        std::uint64_t n = 0, bs = 0;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                std::uint16_t const v = probe(p), sv = value_from_successors(p);
                                if (v != sv && bs++ < 3) std::cerr << "S " << fen_of(p) << " full " << show_value(v) << " from its moves " << show_value(sv) << std::endl;
                                ++n;
                        }
                        checked += n; bad_s += bs;
                });
        double const t_succ = seconds_since(t1);
        auto const t2 = std::chrono::steady_clock::now();
        // (2) the final files against the full file, the positions without a capture
        for (int s = 0; s < ns; ++s) {
                std::vector<std::uint16_t> d, w;
                if (!decode_sub_table(probe_table(c, 0, s), size, d, &why) || !decode_sub_table(probe_table(c, 1, s), size, w, &why)) {
                        std::cerr << probe_name(c) << ": " << why << std::endl; return false;
                }
                std::vector<std::uint16_t> const& f = full[std::size_t(s)];
                for_blocks(policy, size, [&](std::uint64_t a, std::uint64_t b) {
                        std::uint64_t n = 0, bd = 0, bw = 0;
                        for (std::uint64_t i = a; i < b; ++i) {
                                Pos p;
                                mi.pos(i, s, p);
                                if (has_capture(p)) continue;
                                std::uint16_t const v = from_depth(Metric::dtm, f[i], 0);
                                if (d[i] != f[i] && bd++ < 3) std::cerr << "D " << fen_of(p) << " .dtm " << d[i] << " full " << f[i] << std::endl;
                                if (w[i] != wdl_of(v) && bw++ < 3) std::cerr << "W " << fen_of(p) << " .wdl " << w[i] << " full " << show_value(v) << std::endl;
                                ++n;
                        }
                        compared += n; bad_d += bd; bad_w += bw;
                });
        }
        double const t_cmp = seconds_since(t2);
        g_frozen = false;
        g_sink = nullptr;
        bool const ok = bad_s == 0 && bad_d == 0 && bad_w == 0 && !sink.beyond();
        std::cout << "tbver " << probe_name(c) << " dtm (full files): " << thousands(checked.load()) << " positions checked against their moves ("
                  << duration(t_succ) << "), " << bad_s.load() << " differ; " << thousands(compared.load()) << " positions of the .dtm and .wdl compared with the full file ("
                  << duration(t_cmp) << "), " << bad_d.load() << " .dtm and " << bad_w.load() << " .wdl differ; " << duration(seconds_since(t0)) << ", peak RSS "
                  << peak_rss_mb() << " MB" << (ok ? ", ok" : ", DIFFERENCES") << std::endl;
        return ok;
}

// every stored material whose .dtm and .wdl files exist in the store (for queries and whole-store checks)
std::vector<Material> open_store(std::string const& dir, int n)
{
        std::vector<Material> out;
        for (Material const m : stored_materials_up_to(n)) {
                if (!std::filesystem::exists(probe_path(dir, m, "dtm"))) continue;
                mat_index(m);
                mat_index(mirror_of(m));
                std::string why;
                if (!open_probe_file(dir, m, "dtm", &why) || !open_probe_file(dir, m, "wdl", &why)) { std::cerr << why << std::endl; std::exit(1); }
                out.push_back(m);
        }
        return out;
}

// probe <dir> [FEN...]: the value of each position from the probe files, and of each of its moves
bool probe_positions(std::string const& dir, std::vector<std::string> fens)
{
        g_dir = dir;
        if (fens.empty()) fens.push_back(start_fen());
        open_store(dir, 64);
        g_frozen = true;
        for (std::string const& fen : fens) {
                Pos p;
                if (!parse_fen(fen, p)) { std::cerr << "bad FEN " << fen << std::endl; return false; }
                std::cout << fen << "\tdtm " << show_value(probe(p)) << "\twdl " << int(probe_file_wdl(p)) << std::endl;
                for (auto const& mv : moves(p))
                        std::cout << "  " << fen_of(mv.next) << "\t" << show_value(move_value(p, mv)) << " (for the side to move)" << std::endl;
        }
        return true;
}

// the values of every slot of a finished material from its final files (for the commands full and stats): the .dtm's
// stored depth indices, decoded straight into a byte per slot (two only beyond a byte), and each capture position (a
// don't-care in the .dtm) the depth of the best of its captures, put in its place, through the other materials' .dtm
// files (decoded in memory, flatten_inputs). val: per side to move (a one-sided material: White to move only); the
// value of a slot: from_depth(Metric::dtm, val[s].at(i), 0)
template<class ExecutionPolicy>
bool final_values(std::string const& dir, Material c, ExecutionPolicy const& policy, std::array<FlatTable, 2>& val)
{
        if (g_full) { std::cerr << "from the .dtm files, not with EGDB_FULL=1" << std::endl; return false; }
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        open_inputs(dir, c);
        flatten_inputs(c, policy);
        std::string why;
        if (!open_probe_file(dir, c, "dtm", &why)) { std::cerr << why << std::endl; return false; }
        for (int s = 0; s < sides(c); ++s) {
                sl::Table const& T = probe_table(c, 0, s);
                FlatTable& F = val[std::size_t(s)];
                bool wide = false;
                if (!T.is_const)
                        for (std::size_t k = 0; k < T.g.val12.size(); ++k) wide |= T.g.val12[k] != 0xffff && T.g.val12[k] > 254;
                if (T.is_const && T.const_value <= 254) F.v8.assign(mi.size, std::uint8_t(T.const_value));
                else if (T.is_const) F.v16.assign(mi.size, std::uint16_t(T.const_value));
                else if (!wide) {
                        if (!sl::decode_all(T, F.v8, &why) || F.v8.size() != mi.size) { std::cerr << probe_name(c) << ": " << why << std::endl; return false; }
                }
                else {
                        std::vector<std::uint16_t> d;
                        if (!decode_sub_table(T, mi.size, d, &why)) { std::cerr << probe_name(c) << ": " << why << std::endl; return false; }
                        F.v16 = std::move(d);
                }
                for (bool again = true; again;) {                     // once more in two bytes if a capture position needs them
                        std::atomic<bool> beyond{ false };
                        for_blocks(policy, mi.size, [&](std::uint64_t lo, std::uint64_t hi) {
                                for (std::uint64_t i = lo; i < hi; ++i) {
                                        Pos p;
                                        mi.pos(i, s, p);
                                        if (!has_capture(p)) continue;
                                        int const d = to_depth(Metric::dtm, value_from_successors(p));
                                        if (!F.v16.empty()) F.v16[i] = std::uint16_t(d);
                                        else if (d <= 254) F.v8[i] = std::uint8_t(d);
                                        else beyond.store(true, std::memory_order_relaxed);
                                }
                        });
                        again = beyond;
                        if (again) { F.v16.assign(F.v8.begin(), F.v8.end()); F.v8 = {}; }
                }
        }
        return true;
}

template<class ExecutionPolicy>
bool write_full(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        std::array<FlatTable, 2> val;
        if (!final_values(dir, c, policy, val)) return false;
        g_frozen = true;
        SubTables st;
        write_log_head();
        full_sub_tables(c, [&](int s, std::uint64_t i) { return from_depth(Metric::dtm, val[std::size_t(s)].at(i), 0); }, st);
        std::uint64_t const bytes = write_files(dir, c, st).bytes[0];
        g_frozen = false;
        std::cout << "full " << probe_name(c) << ": " << thousands(bytes) << " bytes (.dtm " << thousands(std::filesystem::file_size(probe_path(dir, c, "dtm")))
                  << "), " << duration(seconds_since(t0)) << std::endl;
        return true;
}

// reencode <dir> <out> wp bp wm bm: the .dtm and .wdl of a finished material written again from the values its .dtm
// stores (the capture positions are don't-cares in both), into <out>/dtm and <out>/wdl; for tests of the compressor
// (the files must be byte-identical to <dir>'s; EGDB_REPAIR=ref: by the reference compressor)
template<class ExecutionPolicy>
bool reencode(std::string const& dir, std::string const& out_dir, Material c, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        g_dir = dir;
        MatIndex const& mi = mat_index(c);
        std::string why;
        if (!open_probe_file(dir, c, "dtm", &why)) { std::cerr << why << std::endl; return false; }
        int const ns = sides(c);
        std::array<std::vector<std::uint16_t>, 2> d;
        for (int s = 0; s < ns; ++s)
                if (!decode_sub_table(probe_table(c, 0, s), mi.size, d[std::size_t(s)], &why)) { std::cerr << probe_name(c) << ": " << why << std::endl; return false; }
        double const t_decode = seconds_since(t0);
        reset_peak_rss();
        auto const tw = std::chrono::steady_clock::now();
        SubTables st;
        write_log_head();
        probe_sub_tables(c, [&](int s, std::uint64_t i) { return from_depth(Metric::dtm, d[std::size_t(s)][i], 0); }, policy, st);
        write_files(out_dir, c, st);
        std::cout << "reencode " << probe_name(c) << ": decoded in " << duration(t_decode) << ", written in " << duration(seconds_since(tw)) << " on " << g_threads
                  << " threads" << (g_repair_ref ? " (reference compressor)" : "") << ", peak RSS while writing " << thousands(peak_rss_mb()) << " MB" << std::endl;
        return true;
}

// stats <dir> wp bp wm bm: the stats file of a finished material (log/gen/<name>.stats, as the build option stats
// writes it) from its final files, after the fact
template<class ExecutionPolicy>
bool stats_after(std::string const& dir, Material c, ExecutionPolicy const& policy)
{
        auto const t0 = std::chrono::steady_clock::now();
        std::array<FlatTable, 2> val;
        if (!final_values(dir, c, policy, val)) return false;
        MatIndex const& mi = mat_index(c);
        bool const one = sides(c) == 1;
        write_stats(dir, c, mi, [&](int s, std::uint64_t i) {
                return from_depth(Metric::dtm, one && s == 1 ? val[0].at(mirror_index(mi, i)) : val[std::size_t(s)].at(i), 0);
        }, policy);
        std::cout << "stats " << probe_name(c) << ": " << dir << "/log/gen/" << probe_name(c) << ".stats, " << duration(seconds_since(t0)) << ", peak RSS "
                  << thousands(peak_rss_mb()) << " MB" << std::endl;
        return true;
}
} // namespace

int main(int argc, char* argv[])
{
        init_tables();
        init_cc();
        g_granularity = Granularity::material;             // tbgen's default: the whole material class (dtz: by total tempo)
        std::vector<std::string> a(argv + 1, argv + argc);
#if EGDB_TBVER
        // tbver <dir> wp bp wm bm [seq|par|threads=N]: ver of one material's probe files (Ronald's rtbver; dtm). Built from
        // this source with -DEGDB_TBVER=1, the program offers nothing else
        if (a.size() == 1 && a[0] == "board") {
                std::cout << board_name() << (CHECKERS ? " checkers" : " international") << " mirror=" << mirror_name() << " men=" << start_men() << " objective=" << objective_name() << std::endl;
                return 0;
        }
        if (a.size() != 5 && a.size() != 6) { std::cerr << "usage: tbver <dir> wp bp wm bm [seq|par|threads=N]" << std::endl; return 2; }
        {
                int const wp = std::stoi(a[1]), bp = std::stoi(a[2]), wm = std::stoi(a[3]), bm = std::stoi(a[4]);
                if (wm < 0 || bm < 0 || wm > wp || bm > bp) { std::cerr << "not a material: wp bp wm bm" << std::endl; return 2; }
                Material const c{ wm, wp - wm, bm, bp - bm };
                g_metric = Metric::dtm;
                g_full = full_from_env();
                bool const par = a.size() == 6 && (a[5] == "par" || a[5].starts_with("threads="));
                std::optional<oneapi::tbb::global_control> limit;
                if (a.size() == 6 && a[5].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[5].substr(8))); limit.emplace(oneapi::tbb::global_control::max_allowed_parallelism, g_threads); }
                bool const ok = g_full ? (par ? tbver_full_material(a[0], c, std::execution::par) : tbver_full_material(a[0], c, std::execution::seq))
                                       : (par ? tbver_material(a[0], c, std::execution::par) : tbver_material(a[0], c, std::execution::seq));
                return ok ? 0 : 1;
        }
#elif EGDB_TBPROBE
        // tbprobe <dir> [FEN...|-]: the value of each position and of each of its moves, from a store's probe files (as
        // tbgen probe). Built from this source with -DEGDB_TBPROBE=1, the program offers nothing else
        if (a.size() == 1 && a[0] == "board") {
                std::cout << board_name() << (CHECKERS ? " checkers" : " international") << " mirror=" << mirror_name() << " men=" << start_men() << " objective=" << objective_name() << std::endl;
                return 0;
        }
        if (a.empty()) { std::cerr << "usage: tbprobe <dir> [FEN...|-]   (no FEN: the start position; -: the FENs on stdin, one per line)" << std::endl; return 2; }
        {
                std::vector<std::string> fens(a.begin() + 1, a.end());
                if (fens.size() == 1 && fens[0] == "-") {
                        fens.clear();
                        for (std::string line; std::getline(std::cin, line);)
                                if (auto const b = line.find_first_not_of(" \t\r"); b != std::string::npos)
                                        fens.push_back(line.substr(b, line.find_last_not_of(" \t\r") - b + 1));
                        if (fens.empty()) return 0;
                }
                return probe_positions(a[0], fens) ? 0 : 1;
        }
#endif
        auto mat_at = [&](std::size_t i) {                             // wp bp wm bm
                int const wp = std::stoi(a[i]), bp = std::stoi(a[i + 1]), wm = std::stoi(a[i + 2]), bm = std::stoi(a[i + 3]);
                if (wm < 0 || bm < 0 || wm > wp || bm > bp) { std::cerr << "not a material: wp bp wm bm" << std::endl; std::exit(2); }
                return Material{ wm, wp - wm, bm, bp - bm };
        };
        if (a.size() == 1 && a[0] == "board") {                      // the board this binary was built for (its tree's name)
                std::cout << board_name() << (CHECKERS ? " checkers" : " international") << " mirror=" << mirror_name() << " men=" << start_men() << " objective=" << objective_name() << std::endl;
                return 0;
        }
        if ((a.size() == 2 || a.size() == 3) && a[0] == "bench") {   // what the rules cost per position
                run_bench(std::stoi(a[1]), a.size() == 3 ? std::stoi(a[2]) : 2000);
                return 0;
        }
        if (a.size() == 3 && a[0] == "check") return check_material(a[1], a[2]);
        if (a.size() >= 3 && (a[0] == "configure" || a[0] == "plan") && parse_metric(a[2])) {
                g_full = full_from_env();
                // the needs are the engine's (bits=, primary=wdl as for build); `old` gives those of the older loops
                g_engine = g_cell8 = true;
                for (std::size_t i = 3; i < a.size(); ++i) {
                        if (parse_granularity(a[i])) {}
                        else if (a[i].starts_with("bits=")) g_eng.bits = std::stoi(a[i].substr(5));
                        else if (a[i] == "primary=wdl") g_eng.bits = 4;
                        else if (a[i] == "primary=depth") {}
                        else if (a[i] == "old") g_engine = false;
                        else { std::cerr << "configure n wdl|dtz|dtc|dtm [material|tempi|configuration] [bits=N] [primary=wdl] [old]" << std::endl; return 2; }
                }
                print_plan(stored_materials_up_to(parse_pieces(a[1])));
                return 0;
        }
        if (a.size() >= 7 && a.size() <= 18 && a[0] == "build" && parse_metric(a[6])) {
                bool par = false;                                       // the execution policy: par or seq
                bool primary_wdl = false, bits_given = false;
                std::optional<oneapi::tbb::global_control> limit;       // threads=N: at most N threads for par
                g_engine = g_cell8 = true; g_frontier = false;          // the generic engine, unless an older loop is named
                if (char const* e = std::getenv("EGDB_WDL_NIBBLES"); e && *e == '1') g_wdl_nibbles = true;
                for (std::size_t i = 7; i < a.size(); ++i) {
                        if (a[i] == "seq" || a[i] == "par") par = a[i] == "par";
                        else if (a[i] == "scan" || a[i] == "frontier") { g_frontier = a[i] == "frontier"; g_cell8 = g_engine = false; }
                        else if (a[i] == "cell8") { g_cell8 = true; g_frontier = g_engine = false; }
                        else if (a[i] == "rtb") { g_cell8 = g_rtb = true; g_frontier = g_engine = false; }
                        else if (a[i] == "wdl3" || a[i] == "wdl2") { g_wdl = a[i] == "wdl3" ? 3 : 2; g_cell8 = true; g_frontier = g_engine = false; }
                        else if (a[i] == "wdlz") { g_wdl = 4; g_cell8 = true; g_frontier = g_engine = false; }
                        else if (a[i] == "eng") {}
                        else if (a[i].starts_with("bits=")) { g_eng.bits = std::stoi(a[i].substr(5)); bits_given = true; }
                        else if (a[i] == "primary=wdl" || a[i] == "primary=depth") primary_wdl = a[i] == "primary=wdl";
                        else if (a[i].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[i].substr(8))); limit.emplace(oneapi::tbb::global_control::max_allowed_parallelism, g_threads); par = true; }
                        else if (a[i] == "stats") g_write_stats = true;
                        else if (a[i].starts_with("mem=")) g_mem_mb = std::stoull(a[i].substr(4));
                        else if (a[i] == "groups" || a[i] == "array" || a[i] == "bytes") { g_group_files = a[i] == "groups"; g_byte_sink = a[i] != "array"; g_sink_auto = false; }
                        else if (a[i] == "auto") g_sink_auto = true;
                        else if (parse_granularity(a[i])) {}
                        else { std::cerr << "unknown option " << a[i] << std::endl; return 2; }
                }
                // giveaway (wins in 0, the dtm parity turned over): only the generic engine has the objective's parity
                if (GIVEAWAY && !g_engine) { std::cerr << "build: giveaway is built by the generic engine only (no frontier, scan, cell8, rtb, wdl*)" << std::endl; return 2; }
                if (g_engine) {
                        g_eng.parity = g_eng.ordered && g_metric == Metric::dtm;
                        g_eng.exit_depths = g_eng.ordered && (g_metric == Metric::dtm || (g_metric == Metric::dtc && g_granularity != Granularity::material));
                        // primary=wdl: the depths as a by-product of a 4-bit table (a reduction every other ply is the log)
                        if (primary_wdl && !bits_given) g_eng.bits = 4;
                        if (!(g_eng.bits == 8 || (g_eng.bits == 4 && !g_eng.exit_depths) || (g_eng.bits == 3 && !g_eng.ordered))) {
                                std::cerr << "bits: 8 for every target; 4 for wdl, dtz and dtc with exits in 1 (dtc: whole-material groups); 3 and 2 for wdl" << std::endl;
                                return 2;
                        }
                }
                // the probe files of layout A hold dtm (and the outcome from it); dtc and dtz have no probe files yet
                if (g_metric != Metric::dtm || g_wdl != 0) { std::cerr << "build: dtm only (the probe files of dtc and dtz are not defined yet)" << std::endl; return 2; }
                if (par && !limit) g_threads = int(std::thread::hardware_concurrency());
                g_full = full_from_env();
                bool const ok = par ? build_material(a[1], mat_at(2), std::execution::par) : build_material(a[1], mat_at(2), std::execution::seq);
                return ok ? 0 : 1;
        }
        if ((a.size() == 4 || a.size() == 5) && a[0] == "checkall" && parse_metric(a[3]))
                return check_all(a[1], parse_pieces(a[2]), a.size() == 5 ? std::stoi(a[4]) : 4) ? 0 : 1;
        if (a.size() == 5 && a[0] == "cmp86" && parse_metric(a[4])) return compare_thompson86(a[1], a[2], parse_pieces(a[3])) ? 0 : 1;
        if ((a.size() == 6 || a.size() == 7) && a[0] == "full") {    // full <dir> wp bp wm bm [threads=N]: full/<name>.full from the final files
                Material const c = mat_at(2);
                std::optional<oneapi::tbb::global_control> limit;
                if (a.size() == 7 && a[6].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[6].substr(8))); limit.emplace(oneapi::tbb::global_control::max_allowed_parallelism, g_threads); }
                return write_full(a[1], c, std::execution::par) ? 0 : 1;
        }
        if ((a.size() == 6 || a.size() == 7) && a[0] == "stats") {   // stats <dir> wp bp wm bm [threads=N]: log/gen/<name>.stats from the final files
                Material const c = mat_at(2);
                std::optional<oneapi::tbb::global_control> limit;
                if (a.size() == 7 && a[6].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[6].substr(8))); limit.emplace(oneapi::tbb::global_control::max_allowed_parallelism, g_threads); }
                return stats_after(a[1], c, std::execution::par) ? 0 : 1;
        }
        if ((a.size() == 7 || a.size() == 8) && a[0] == "reencode") {        // reencode <dir> <out> wp bp wm bm [threads=N]: a test of the compressor
                Material const c = mat_at(3);
                std::optional<oneapi::tbb::global_control> limit;
                if (a.size() == 8 && a[7].starts_with("threads=")) { g_threads = std::max(1, std::stoi(a[7].substr(8))); limit.emplace(oneapi::tbb::global_control::max_allowed_parallelism, g_threads); }
                else g_threads = int(std::thread::hardware_concurrency());
                return reencode(a[1], a[2], c, std::execution::par) ? 0 : 1;
        }
        if (a.size() >= 2 && a[0] == "probe") return probe_positions(a[1], std::vector<std::string>(a.begin() + 2, a.end())) ? 0 : 1;
        std::cerr << "usage: tbgen build <dir> wp bp wm bm dtm [seq|par|threads=N] [bits=8|4] [primary=depth|wdl] [frontier|scan|cell8|rtb] [auto|groups|bytes|array] [stats] [material|tempi|configuration] [mem=MB]"
                     " | bench n [samples] | configure n dtm|dtc|dtz [granularity] | check <dir> <name> | checkall <dir> n dtm [threads] | cmp86 <dir> <dir_thompson86> n dtm | probe <dir> [FEN...] | full <dir> wp bp wm bm [threads=N] | stats <dir> wp bp wm bm [threads=N] | reencode <dir> <out> wp bp wm bm [threads=N]" << std::endl;
        return 2;
}
