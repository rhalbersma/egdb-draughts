# pr_check: the local "green" of a pull request

egdb-draughts has no CI: a full check needs the 6×6 stores (tens of GB, ~13 h per game to build), which only a
machine that has built them holds. A pull request is green when `pr_check.sh` says so on such a machine. For the
branch merged with `origin/main` (nothing is pushed), the check:

1. builds the branch from scratch (`rm -rf build`, all toolchains);
2. runs `src/repair_par_test.cpp`, the parallel RePair against the sequential one;
3. installs the toolchain into a small database project, as [`examples/solving_6x6`](../../examples/solving_6x6/), and
   builds the six 6×6 databases (international and checkers, standard, giveaway and breakthrough) up to 7 pieces.
   tbver checks every material inside the build, and `ctest` checks every file;
4. probes 1,500 random positions of 2 to 7 pieces and all their moves (`fens.py`, seed 1) with the new
   `tbgen probe` and `tbprobe`, and compares them with the values of the full verified stores.

The check takes some 35 minutes on 10 cores. Its last line is `GREEN` or `RED: <what failed>`.

| file | |
|---|---|
| `pr_check.sh <branch>` | the check of one branch |
| `pr_merge.sh <pr>...` | pull requests in order: each checked against the main of that moment; green: the result as a comment, out of draft, base main, merged (a merge commit); red: the result as a comment, and stop |
| `fens.py` | the random positions |
| `norm.py` | probe output as `FEN value` lines, to compare |

```bash
scripts/pr_check/pr_check.sh vm/my-branch
```

```bash
scripts/pr_check/pr_merge.sh 80 81
```

| setting | default | |
|---|---|---|
| `EGDB_CHECK_WORKTREE` | `~/projects/egdb-ci` | a worktree kept for the check (created if missing); the branch is checked out there, detached |
| `EGDB_CHECK_REF` | `~/projects/solving_6x6` | the database project with the full 6×6 stores and their toolchain |
| `EGDB_CHECK_OUT` | `/tmp/egdb-pr-check/<branch>` | the logs and the small stores |
| `EGDB_CORES` | all | |
| `EGDB_DOWNLOAD_DIR` | unset | passed to CMake (where Boost's tarball is kept) |
| `EGDB_VENV` | `~/projects/egdb-venv` | a venv with CMake and Snakemake (see the main README for the versions), put first on the `PATH` |
