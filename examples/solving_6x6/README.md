# solving_6x6: a database project

The endgame databases of the 6×6 games as a plain CMake project: `src/` says what to build, `build/` holds what was
built, and the toolchain (the builders, as a compiler) is installed beside them. Copy this folder anywhere (it does not
need the egdb-draughts sources) and treat it as any C++ project.

```
solving_6x6/
  CMakeLists.txt        find_package(egdb) in toolchain/, then src/
  src/CMakeLists.txt    what to build: egdb_databases(RULES ... OBJECTIVES ... BOARDS ... PIECES ...)
  toolchain/            the installed toolchain (not under build/: rm -rf build keeps it)
  build/<name>/         one store per database: dtm/, wdl/, log/, config.yaml, configure-*.tsv
```

## The toolchain

egdb-draughts is a database builder collection, built as GCC is: a `tbgen` (builder), a `tbver`
(verifier) and a `tbprobe` (lookup) per rules, objective and board, named like cross compilers,
`<rules>[-<objective>]-<board>-tbgen`:

| | standard (no moves loses) | giveaway (no moves wins) | breakthrough (first promotion wins) |
|---|---|---|---|
| international | `international-6x6-tbgen` | `international-giveaway-6x6-tbgen` | `international-breakthrough-6x6-tbgen` |
| checkers | `checkers-6x6-tbgen` | `checkers-giveaway-6x6-tbgen` | `checkers-breakthrough-6x6-tbgen` |

and `checkers-8x8-tbgen`, `international-10x10-tbgen` and a few more boards. Build it and install it into the project:

```bash
cmake -S <egdb-draughts> -B <egdb-draughts>/build
```

```bash
cmake --build <egdb-draughts>/build -j
```

```bash
cmake --install <egdb-draughts>/build --prefix toolchain
```

`-DEGDB_TOOLCHAINS="international-6x6;checkers-giveaway-6x6"` builds only those (gcc's `--enable-targets`; default
all). The install holds the tools, the Snakefile and the CMake package with `egdb_databases()`, and records the commit
it was built from.

## What to build

`src/CMakeLists.txt` is a matrix: one database per rules × objective × board, each named after its toolchain.

```cmake
egdb_databases(RULES international checkers OBJECTIVES standard giveaway breakthrough BOARDS 6x6 PIECES 6v6)
```

One database at a time: `egdb_database(<name> RULES <rules> [OBJECTIVE <objective>] BOARD <board> PIECES <pieces>)`.
`PIECES 6v6` is every material of the games that start with 6 men a side; `PIECES 8` every material of up to 8
pieces. Options: `GRANULARITY` (auto, material, tempi, configuration), `POLICY` (share, auto, fill, par, seq), `VER`
(ON: tbver after every material), `FULL` (ON: the gens and vers read the materials they need from their full files,
an intermediate removed once nothing needs it; OFF: from their `.dtm` files, much slower). `FULL ON` builds only on
verified files, so `VER OFF` needs `FULL OFF`.

## Configure, build, test

```bash
cmake -B build
```

```bash
cmake --build build
```

```bash
ctest --test-dir build -j 10
```

| step | what it does |
|---|---|
| `cmake -B build` | runs each toolchain's `configure` once: the materials and their memory needs (`configure-*.tsv`), and the Snakemake config (`config.yaml`: the tools, the settings and the toolchain's commit) in `build/<name>/` |
| `cmake --build build` | every database, one after another, each on the whole machine (Snakemake inside; a failed material does not stop the others). Run again, it checks that everything is done |
| `--target checkers-giveaway-6x6` | one database |
| `--target checkers-giveaway-6x6.08-04-04-04-04` | one material, and the materials it needs |
| `--target clean` | removes what the builds wrote (`dtm/`, `wdl/`, `full/`, `log/`), keeping the configuration; `rm -rf build` removes all |
| `ctest --test-dir build` | one test per material: the integrity of its probe files (the tag, the XXH64 at the end, the structure); a material not built yet is skipped. `-L checkers-giveaway-6x6` for one database |

tbver, the integration test (every position against its moves), runs inside the build after every material.

Then ask a database for positions (FEN, White's squares then Black's, `K` for a king; no FEN: the start position; `-`:
the FENs on stdin, one per line). Each line gives the value of the position, then the value of each of its moves:

```bash
toolchain/bin/international-6x6-tbprobe build/international-6x6 W:W13,14,15,16,17,18:B1,2,3,4,5,6
```

The machine is not part of `src/`: it is set in the cache, as any build setting.

| setting | default | |
|---|---|---|
| `EGDB_MEMORY` | 75 % of the physical memory | the memory budget of the jobs together: MiB, or `512M`, `44G`, `1T`; `0`: no budget |
| `EGDB_CORES` | the logical cores | jobs side by side (Snakemake's `--cores`) |
| `EGDB_SNAKEMAKE` | found on the `PATH` | Snakemake 8 or 9 |

```bash
cmake -B build -DEGDB_MEMORY=44G -DEGDB_CORES=10
```
