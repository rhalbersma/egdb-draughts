# tbgen: endgame databases for draughts and checkers, by the method of Syzygy

`tbgen.cpp` builds endgame databases by the method of Ronald de Man's `rtbgen`: its passes follow his and share their
vocabulary, but none of his code is used. (`rtbgen` is the generator of the Syzygy tablebases for chess, whose `r`
names its variant, regular chess, as `a` names atomic and `s` suicide.) Here the binaries are named as GCC names its
cross compilers, `<rules>[-<objective>]-<board>-tbgen`: the rules (**international** draughts, or English
**checkers**, `-DEGDB_6X6_CHECKERS=1`), the objective (standard, or **giveaway**: no moves wins, or **breakthrough**:
the first promotion wins; `-DEGDB_OBJECTIVE=0, 1, 2`) and the board, 6×6 by default, any tabula draughts board
(bitboards in blocks of 64 squares) with `-DEGDB_WIDTH`, `-DEGDB_HEIGHT`, `-DEGDB_PARITY` (a1 dark or light) and
`-DEGDB_LAKE` (removed squares), or a tabula preset with `-DEGDB_BOARD`. CMake builds the 6×6 arsenal (both rules ×
the three objectives, e.g. `international-6x6-tbgen`, `checkers-giveaway-6x6-tbgen`) and `checkers-8x8-tbgen`,
`international-10x10-tbgen`, `checkers-8x8-p0-tbgen`, `international-10x10-j10-tbgen`, `international-6x5-tbgen`,
`international-12x12-tbgen` (`-DEGDB_TOOLCHAINS=` picks some). Where the board has no colour mirror (an odd width with
an even height, or a lake that is not symmetric), every material is built in both colours. Below, `tbgen` stands for
either. The method is adapted to draughts as laid out in the design notes,
[`literature/egdb_primitives.md`](../literature/egdb_primitives.md). It shares its metrics, materials, index, groups
and unmoves with [`thompson86`](../thompson86/) (`src/materials_6x6.hpp`); what differs is the sidedness and the
passes.

| | `thompson86` | `tbgen` |
|---|---|---|
| sides | one, half results: White-to-move wins (`dmW-wtm`), Black-to-move losses (`dmL-btm`) | two, full results: both sides to move, wins, draws and losses (`dtm-wtm`, `dtm-btm`) |
| materials (≤ 6 pieces) | 155: every material and its colour mirror | 82: one of each mirror pair, the other looked up as its mirror image |
| per round | bit planes: the new wins and losses as frontiers | the same frontiers (default), or as `rtbgen` full scans of the byte array for the values of the previous ply (`rounds=scan`) |
| losses | candidates checked forward (1996 style: masked late) | `rtbgen`'s `check_loss` on every predecessor of a new win |
| outcomes, a by-product | half: `isW-wtm`, `isL-btm`, one bit per position | full: `wdl-wtm`, `wdl-btm`, two bits per position |

## The pipeline: tbgen, then tbver (layout A)

As Ronald's `rtbgen` and `rtbver`, two programs; the Snakefile runs both in one run, two jobs per material, `gen_<m>`
and `ver_<m>`, interleaved: a material's ver is scheduled as soon as its probe files exist, next to the other gens.

* **`tbgen`** (`<toolchain>-tbgen`) builds one material per call, in the order of captures and promotions. It solves
  the material in memory, reading the materials its moves lead into from their **full files** (pass 0 and the exits:
  one read per lookup), and at the end writes, from the values still in memory, its own full file and then its two
  **probe files**, which the search reads: one grammar at a time (the full file a side at a time, then the `.dtm` and
  `.wdl` of each side), so the write needs no more memory than the probe files alone. No checks inside.
* **`tbver`** (`<toolchain>-tbver`, built from the same source with `-DEGDB_TBVER=1`) verifies one material in two
  steps. First its full file: every position of both sides, the capture positions too, against its moves, read from
  the full files of the materials it leads into and from its own. A table of distances that agrees with every move is
  the table: a draw stored as a win, or a win one ply too long, contradicts some position's moves. Then the probe
  files against the full file, at every position without a capture: the `.dtm` holds its depth and the `.wdl` its
  outcome. That is a comparison, no moves: the search resolves a capture position through its captures, into smaller
  materials whose probe files equal their full files in the same way, so by induction it finds the full file's value.
* **A gen builds only on verified files**: it waits for the vers of the materials its moves lead into. A full file is
  intermediate: the Snakefile (Snakemake `temp`) removes it once the material's own ver and the gens and vers of every
  material that reads it are done (`--notemp` keeps them). `full=0` (or `EGDB_FULL=0` for the programs) gives the
  earlier pipeline: the gens read the `.dtm` files, resolving a capture position through its captures, recursively,
  and ver rebuilds the material from its `.dtm` file; `ver=0` skips ver, only with `full=0`.
* Measured on `10-05-05-00-05` and `11-05-06-00-06` (3 threads): gen + ver 40 s and 53 s with the `.dtm` files,
  12 s and 13 s with the full files (pass 0 11 to 16 times faster, ver about 10 times); a fresh 4v4 store (105
  materials) through the Snakefile gives probe files equal byte for byte to those of the earlier pipeline. A store
  built without full files gets them from its probe files with `<toolchain>-tbgen full <dir> wp bp wm bm` (slow: it resolves every
  capture position through its captures).
* **A finished material has no jobs**: once its ver has passed and its full file is gone (removed as temp, or never
  written, as in a store built with `full=0`), its probe files are inputs like any source file, so a finished store has
  nothing to do whichever pipeline built it. A material still to build that leads into it (a store taken to more
  pieces) gets its full file back from rule `full_<m>`, the `full` command above, run only then and removed again once
  read.

A store is `<data>/<rules>/<board>` (e.g. `data/international/6x6`), flat:

| path | contents |
|---|---|
| `dtm/<name>.dtm` | the dtm of each side to move: the result |
| `wdl/<name>.wdl` | the outcome of each side to move, from the same values |
| `full/<name>.full` | intermediate: the depth index of every position, the capture positions too (the `.dtm`'s format, the tag `<rules> <board> full`); removed once every job that reads it is done |
| `log/gen/<name>.log` | the gen job's log, and its `<name>.stats` (by default; `stats=0`: none; for a store built without them, `<toolchain>-tbgen stats <dir> wp bp wm bm` writes the same file from the probe files): positions per number of plies, and the longest win and loss with a position. A line per pass: pass 0 per side to move (the exits), then a sweep per ply with the depths it decides (`4/5`: the side to move's losses in 4 plies, the other side's wins in 5), `N/A` for the last ones, which only close the solve; the `done` line with the number of passes and the deepest value; a line per sub-table written (full, `.dtm`, `.wdl`, each White then Black to move; its bytes, bits per position and positions per byte, the capture positions counted) and one for the files |
| `log/ver/<name>.log`, `<name>.ok` | the ver job's log, and its marker once the probe files passed |

A material is named `<np>-<wp>-<bp>-<wm>-<bm>` (pieces, white pieces, black pieces, white men, black men, two digits
each), e.g. `dtm/12-06-06-03-03.dtm`. The full files are the files between the jobs: a gen needs the full files of the
materials its moves lead into and their vers' `.ok` markers; a ver needs its material's `.dtm`, `.wdl` and full file
and the same inputs. Nothing else is written.

**The probe files.** Both are in the file format of [`syzygy_layouts`](../syzygy_layouts/): a RePair grammar over 4 KiB pages,
12-bit symbols, Huffman codes on the pages of the `.dtm` and fixed 12-bit codes on those of the `.wdl`, one sub-table
per side to move (one for a material that is its own colour mirror).

| file | value per position |
|---|---|
| `.dtm` | 0 a draw, else 1 + the plies. A win always takes an odd number of plies and a loss an even number, so the value carries its class |
| `.wdl` | the outcome (0 draw, 1 loss, 2 win) |

The positions where the side to move has a capture are left out (don't-cares, filled with the value before them, so
that runs extend); nothing else is. The lookup: a position whose side to move has a capture is the best of its
captures, into smaller materials, recursively; any other position is one read. The grammar is built in memory from
the values in memory (`src/repair_vf.hpp`, `pair_wide`), one sub-table at a time on all the job's threads: the
positions in a byte each while the symbols fit in one (in place in 16 bits beyond), cut into a part per thread at
places no chosen pair crosses, the pair counts kept up to date by what each pass changes. The grammar is that of the
single-threaded `compress_wide_source` symbol for symbol, so the files are byte-identical whatever the threads
(`EGDB_REPAIR=ref` builds them with `compress_wide_source` instead). `tbgen reencode <dir> <out> wp bp wm bm` writes a
finished material's `.dtm` and `.wdl` again from its `.dtm` into `<out>`, to compare. At 6 v 6 (`10-04-06-01-01`, 4
sub-tables of 154 million positions): 22 s on 10 threads, 49.5 s on one, against 1 min 47 s for `compress_wide_source`;
the largest material, `12-06-06-02-03` (2.0 billion positions a side), 2 min 43 s and 11.6 GB.

Integrity: a CRC32C of the front part (directory, grammar, index) and of every page, checked as a page is decoded;
the 32 spare bytes of the header hold the tag `<rules> <board> <metric>` (e.g. `international 6x6 dtm`), and every
reader refuses a file with another tag; after the last page (written whole) come 8 bytes, the XXH64 (seed 0,
Boost.Hash2, computed page by page) of every byte before them, the same as `xxhsum -H64` of the file without its last
8 bytes.

A material that is its own colour mirror (the same men and the same kings on both sides, e.g. `12-06-06-03-03`) has one
sub-table per file, White to move: with Black to move a position is its mirror image with White to move, and every
reader mirrors it first. Its build uses one table for both sides (the material solved whole). By `tempi` or
`configuration` its groups come in twins: a group's Black-to-move positions are the mirror images of the White-to-move
positions of the group with the two tempi swapped (by configuration, the men mirrored too), so solving one solves both
and the twin is skipped (`pair_twins`). `EGDB_TWO_SIDED` in the environment keeps both sides.

**Index order is build order.** A material's index is its men index times the king placements plus the king index;
the men index ranks the white men (colex), then the black men among the free squares counted down from the end of
the white men's block. A white man moves to a lower square (a lower rank, an earlier block) and a black man to a higher
one (a higher colex rank, a lower index in the block), so every man move lowers the men index. By `configuration` the
groups are the configurations in index order: the group files are the material's own tables in slot order, a lookup
reads its slot, and a twin is copied into its place when its turn comes. This needs the squares numbered row by row
from White's promotion row (a `static_assert` at `MatIndex`), whatever the move generator's padded embedding.

Only dtm is built for now. dtc and dtz need only the outcome of the materials their moves lead into (every move out
of a material is a goal move there), which the `.wdl` files hold; their own probe files are not defined yet.

**The pieces of a run.** `12` names every material of at most 12 pieces, `6v6` every material of at most 6 pieces
against at most 6: `tbgen plan 6v6 dtm`, `pieces=6v6` for the Snakefile. A game that starts with 6 men a side never
leaves 6v6: 378 materials and 63,836,439,921 positions, against 833 materials for `12`. `plan` lists the jobs with
their positions and memory, and how many materials each reads and is read by.

These are **full results** (win, draw and loss), where `thompson86` stores **half results** (`dmW`, `dmL`, `isW`,
`isL`).

The value for the side to move, in the build: 0 a draw, 2n a win in n plies, 2n + 1 a loss in n plies (n = 0: no
move), 16 bits; in memory one byte per position and side, the `.dtm` value (escape tokens beyond a byte's direct
range). Exact plies in every metric. The three metrics are those of `thompson86`:

| metric | the count ends at |
|---|---|
| `dtm` | the end of the game |
| `dtc` | the end, or a capture or promotion |
| `dtz` | the end, or a capture or man move |

## Passes

Captures and promotions (and in dtz man moves, which end the count) are looked up forward in pass 0, in the probe files
of finished materials: no uncaptures. At the default granularity a dtm or dtc material is one group, with king moves and man moves
inside; a dtz material is solved one total tempo at a time (as `thompson86`'s 1996 style), with only king moves inside.

* **pass 0**: every position looks up its moves out of the group. Without a move inside it is decided at once
  (captures are compulsory); otherwise it keeps its fastest win and its slowest loss through an exit (no loss if an
  exit draws or wins).
* **round n, losses in n**: every win in n − 1 unmoves to its predecessors, and each
  undecided predecessor whose exits lose by n is checked forward (`check_loss`): lost iff every move inside leads to a
  win in fewer than n plies. Also every undecided position whose exits lose in exactly n.
* **round n, wins in n**: the undecided predecessors of the losses in n − 1 win in n, and so does every undecided
  position whose exit wins in n.

Two ways to find the wins and losses of the previous ply, with byte-identical files:

* **frontier** (default): bit planes of the wins and losses found in the previous round, and lists by level of the
  positions decided in pass 0 and of the exit seeds. A round visits only these.
* **scan** (`rounds=scan`), as `rtbgen`: every round scans the whole byte array twice, once for the wins and once for
  the losses of the previous ply.

The losses of a round read only the wins of earlier rounds, and the wins only the losses of earlier rounds, so each
half is one `std::for_each` over blocks of positions, `seq` or `par` (every writer writes the same value, through
relaxed `std::atomic_ref`, the frontier bits through `fetch_or`): the files are the same either way. Before the passes
a build opens every probe file it can reach and fills the index memo, so the parallel passes only read those maps. Positions
decided in pass 0 can have any depth; they are a frontier at their own level, and `check_loss` must not count a win
deeper than n − 1.

Disk, as rule 6: the group's arrays in RAM; finished materials read through read-only memory maps of their probe
files; each probe file written once, sequentially, under another name and then renamed.

## The generic engine (the default)

```
tbgen build <dir> wp bp wm bm dtm [bits=8|4] [primary=depth|wdl] [material|tempi|configuration] [mem=MB] ...
tbver <dir> wp bp wm bm [seq|par|threads=N]
```

One loop (`solve_group_engine`, synthesis 7.9) builds every target: rtbgen's sweeps with rtbgenp's codes, a sliding
window with reductions, a direction (forward or retrograde) chosen per sweep, over cells of 8, 4 or 3 bits.
* `dtm`: 8 bits (dtz and dtc, which the engine also builds, and the wdl target wait for probe files of their own;
  `build` refuses them for now).
* `tempi` and `configuration` cut a material into finer groups (man moves become exits with their depths).
* The older loops stay available by name as references: `cell8`, `rtb`, `frontier`, `scan` (and for dtc and dtz
  `wdl3`, `wdl2`, `wdlz`).
* `EGDB_RTB_WINDOW=k` forces a small window, `EGDB_RTB_DIR=retro|forward|auto` the direction.
* `tbprobe <dir> [FEN...|-]` (`<toolchain>-tbprobe`, a program of its own as tbver; `tbgen probe` does the same): the
  value of positions and of their moves from a store's probe files; `-` reads the FENs from stdin, one per line.
* `tbgen/Snakefile` drives a whole run: memory first, then cores (`policy=share`), the critical path on all cores,
  and `granularity=auto`: a material is cut into finer groups only if it does not fit the budget whole.

## rtbgen's sweeps (`rtb`) and the WDL loops (`wdl3`, `wdl2`)

Instead of `cell8`, the build options take (synthesis §7.6–7.8):

* **`rtb`** (`solve_group_rtb`, dtm, dtz and dtc, a sliding window with reductions; `EGDB_RTB_WINDOW=k` forces a small
  one for tests): rtbgen's iteration with rtbgenp's codes and names, its `PAWN_WIN` and `PAWN_DRAW` renamed
  (`WIN_IN_ONE + k`, `MATE − k`, `EXIT_WIN`, `EXIT_DRAW`, `CAPT_DRAW`, `CHANGED`, `UNKNOWN`): one sweep per ply over
  one colour, fused win marking, the loss depth from the successors' codes, no exit lists (provisional exit wins as
  `EXIT_WIN` with their depths in a zstd snapshot per block), no test of compulsory capture. Byte-identical to `cell8`.
  `EGDB_RTB_DIR=retro|forward|auto` (default auto) chooses each sweep's direction per table, `EGDB_RTB_ALPHA` (default
  2) its threshold, `EGDB_RTB_TRACE` prints a line per sweep.
* **`wdl3`, `wdl2`** (`solve_group_wdl`): win, draw or loss only, as rule tables on one loop; wdl3 with 8 states
  (fresh and candidate states in the cell, retrograde sweeps), wdl2 Chinook-style with 4 states (forward passes, then a
  queue). Both read only the successors' wdl files; for now they write placeholder depth files beside the wdl files,
  which are the results (identical to `cell8`'s). `EGDB_WDL_NIBBLES=1` stores a cell in a nibble (half the table).
* **`wdlz`** (`solve_group_wdlz`, dtz or dtc): WDL with the depth as a by-product. The WDL loop with rtbgen's ply
  discipline (every exit has depth 1, so a value's depth is the round that decides it), fresh codes in two generations
  (10 states, 4 bits per side), and a log of each round's decisions (a zstd bit map per block), merged at the end into
  the depths. Its dtz and wdl files are identical to `cell8`'s.

## Build and run

As a toolchain and a database project, the way a C++ project uses an installed compiler: build the toolchain here
(`cmake -B build`, `cmake --build build -j`), install it into a database project (`cmake --install build --prefix
<project>/toolchain`), and in the project `cmake -B build`, `cmake --build build`, `ctest --test-dir build`. The project
says what to build in its `src/CMakeLists.txt`, e.g. `egdb_databases(RULES international checkers OBJECTIVES standard
giveaway breakthrough BOARDS 6x6 PIECES 6v6)`; see [`examples/solving_6x6/`](../examples/solving_6x6/). The toolchain's
CMake targets fetch Boost 1.92 (Hash2 and Container) from source. By hand (Boost.Hash2's headers on the include path):

```bash
g++-14 -std=c++23 -O2 -march=native -fopenmp -I<boost-hash2>/include -I<xstd-bits>/include -I<xstd-ints>/include -I<xstd-misc>/include -I<tabula>/include tbgen/tbgen.cpp -lzstd -ltbb -o build/international-6x6-tbgen
```

```bash
snakemake -s tbgen/Snakefile --cores 4 --config engine=build/international-6x6-tbgen dir=data/international/6x6 pieces=8
```

`policy=par` runs each job with `std::execution::par`; `rounds=scan` finds the frontiers by full scans. Development
checks, outside the run, on a finished store: `tbgen checkall <dir> n dtm` builds `egdb_6x6`'s databases in memory and
compares every position of every material (and every value against its recomputation from the successors, and the
`.wdl` against the values); `tbgen cmp86 <dir> <dir_thompson86> n dtm` compares, for every material with at most n
pieces, both colours, the `thompson86` files (`dmW` the White-to-move wins, `dmL` the Black-to-move losses) with the
two-sided values.

**Scalable storage.** The algorithm is rtbgen's; the storage is `thompson86`'s, so a build can shed memory:

| | state the rounds test | values | exit seeds |
|---|---|---|---|
| frontier mode (default) | cumulative bit planes `won`, `lost` (every position decided at a level below the round; pass-0 decisions join at their level), plus `has a move inside`, `every exit loses`, `exits lost by now` | write-only, into a **depth sink** | per-level lists from pass 0 |
| scan mode (rtbgen) | the 16-bit value array of the group, which its frontier scans | the same array, handed to the sink per group | the same lists |

* **depth sink** (`sink=auto|groups|array`, shared with `thompson86`): the material's values in RAM (`array`, rung 0) or
  only the current group's, each finished group appended to a group-order file and mapped read-only for the lookups
  into earlier groups (`groups`, rung 1, under `<dir>/groups/`, removed at the end); `auto` takes the array if rung 0
  fits the job's claim. The probe files are written from the sink.
* **granularity** (`granularity=material|tempi|configuration`, shared with `thompson86`, synthesis §1.1): the whole
  material class (the default), one (White tempo, Black tempo) cell, or one configuration of the men per group; below
  `material` every man move is an exit into an earlier group (rung 2). `tempi` gives the smallest largest group (rung 0
  at most 58 MB at 6 pieces, 2,652 groups, against 103 MB at `material` and 94 MB at `configuration`, where the
  all-men materials' ~100,000 one-position configurations dominate by their metadata).
* **memory-aware scheduling** (synthesis §7.3): `tbgen plan n <metric> [granularity]` prints each stored material's
  sizes and its MB at rung 0 and rung 1, counting the memory-mapped inputs and group-order files whose touched pages
  are resident; the Snakefile turns it into claims (`resources: mem_mb`) and critical-path priorities. Over 1,736
  logged 6-piece builds (both builders, granularities, sinks and modes) no peak exceeded its estimate, which averages
  about twice the peak (worst-case bounds for the lists and the inputs).

At 6 pieces the largest material's peak went from 69–73 MB to 49 MB (`material`, group files) or 58 MB
(`material`, array); with `configuration` groups the peak is 89 MB, set by 03-03-03-03's configuration metadata, and dtm CPU drops to 37.6 s. Every step of
the change left the files byte-identical (frontier and scan, both sinks, every granularity, seq and par, 4 and 6 pieces,
all metrics).

## Results (6 pieces, 4 cores)

82 materials, 53,366,312 positions (both sides to move), 2 × 53.8 MB of bytes and 2 × 13.5 MB of `wdl` per metric;
21,650,623 wins and 11,988,249 losses (both sides to move).

| metric | frontier: wall time, builds (4 jobs, `seq`) | frontier: CPU summed | scan: wall time | scan: CPU summed | longest win | longest loss |
|---|---|---|---|---|---|---|
| dtm | 11.8 s | 36.4 s | 18.0 s | 53.1 s | 69 plies (Black to move, 02-04-00-04) | 68 plies (White to move, 02-04-00-04) |
| dtc | 10.7 s | 33.3 s | 13.0 s | 39.1 s | 43 plies (Black to move, 02-03-01-02) | 42 plies (White to move, 02-03-01-02) |
| dtz | 9.5 s | 28.0 s | 10.1 s | 32.0 s | 27 plies (White to move, 03-03-01-02) | 28 plies (Black to move, 03-03-01-02) |

The two modes were timed back to back; a second frontier run gave 36.3, 32.6 and 27.1 s of CPU. One job at a time
with `par` takes 13–16 s wall: the small materials do not keep four threads busy.

* `checkall`: every material checks out for all three metrics;
* `cmp86`: all 97,762,498 positions of `thompson86`'s 155 materials agree, for all three metrics: the two-sided
  values contain the one-sided files exactly;
* `order`: dtz ≤ dtc ≤ dtm for every win and loss; the `wdl` files of the three metrics are identical;
* `frontier` and `scan` give identical files, and so do `seq` and `par`.

**Against `thompson86` and `egdb_6x6`** (dtm, 4 cores):

| | positions | CPU | per position | wall time |
|---|---|---|---|---|
| `egdb_6x6 build 6` (two-sided, slices, leapfrog) | 51,237,726 | 22.6 s | 0.44 µs | 6.6 s |
| `thompson86` (one-sided, bit planes, 1986 style, configurations) | 97,762,498 | 34.3 s | 0.35 µs | 10.0 s |
| `tbgen`, frontier (two-sided, bit planes) | 53,366,312 | 36.4 s | 0.68 µs | 11.8 s |
| `tbgen`, scan (two-sided, full scans) | 53,366,312 | 53.1 s | 1.00 µs | 18.0 s |

The scans cost dtm a third of its time: a dtm material is one group with up to 69 rounds, and every round scans the
whole group twice. With frontiers `tbgen` is level with `thompson86` for dtm and ahead for dtz. A position here
settles both colours, so per settled cell (positions × colours) the frontier build costs 0.34 µs for dtm and 0.26 µs
for dtz, against `thompson86`'s 0.35 and 0.32. (`egdb_6x6` stores a symmetric material with White to move only,
hence its slightly smaller count.)
