#!/usr/bin/env bash
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)
#
# The local "green" of a pull request (the repository has no CI): <branch> merged with origin/main (detached, nothing
# pushed), built from scratch, the unit test of the parallel RePair, the six 6x6 databases (international and checkers,
# each objective) up to 7 pieces built and verified (tbgen, tbver, ctest), and the values of 1,500 random positions and
# all their moves, from the new tbgen probe and tbprobe, against those of the full verified stores. The last line is
# GREEN, or RED: <what failed>. See README.md.
#
# Use: scripts/pr_check/pr_check.sh <branch>
#   EGDB_CHECK_WORKTREE  a worktree of egdb-draughts kept for the check (default ~/projects/egdb-ci; created if missing)
#   EGDB_CHECK_REF       the database project with the full stores (default ~/projects/solving_6x6)
#   EGDB_CHECK_OUT       where the logs and the small store go (default /tmp/egdb-pr-check/<branch>)
#   EGDB_CORES           cores (default: all)
#   EGDB_DOWNLOAD_DIR    passed to CMake (Boost's tarball), if set
#   EGDB_VENV            a venv with CMake and Snakemake, put first on the PATH (default ~/projects/egdb-venv, if there)
set -uo pipefail
VENV=${EGDB_VENV:-$HOME/projects/egdb-venv}
[ -x "$VENV/bin/snakemake" ] && export PATH=$VENV/bin:$PATH
B=${1:?usage: pr_check.sh <branch>}
HERE=$(cd "$(dirname "$0")" && pwd)
CI=${EGDB_CHECK_WORKTREE:-$HOME/projects/egdb-ci}
REF=${EGDB_CHECK_REF:-$HOME/projects/solving_6x6}
OUT=${EGDB_CHECK_OUT:-/tmp/egdb-pr-check/${B##*/}}
CORES=${EGDB_CORES:-$(nproc)}
fail() { echo "RED: $*"; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT"

# the reference: the positions (seed 1) and their values from the full stores
python3 -I "$HERE/fens.py" 1500 1 > "$OUT/fens.txt"
for g in international checkers; do
    probe=("$REF/toolchain/bin/$g-6x6-tbprobe")
    [ -x "${probe[0]}" ] || probe=("$REF/toolchain/bin/$g-6x6-tbgen" probe)
    "${probe[@]}" "$REF/build/$g-6x6" $(cat "$OUT/fens.txt") | python3 -I "$HERE/norm.py" > "$OUT/ref-$g.txt" \
        || fail "reference values $g ($REF)"
    [ "$(grep -vc '^  ' "$OUT/ref-$g.txt")" = 1500 ] || fail "reference values $g: not 1500 positions ($OUT/ref-$g.txt)"
done

[ -e "$CI/.git" ] || git -C "$HERE" worktree add -q --detach "$CI" origin/main || fail "worktree $CI"
cd "$CI" && git fetch -q origin && git checkout -q --detach "origin/$B" && git merge -q --no-edit origin/main || fail "merge with main"
echo "HEAD $(git rev-parse --short HEAD) = $B + main ($(git rev-parse --short origin/main))"
rm -rf build
cmake -B build ${EGDB_DOWNLOAD_DIR:+-DEGDB_DOWNLOAD_DIR=$EGDB_DOWNLOAD_DIR} > "$OUT/configure.log" 2>&1 || fail "configure ($OUT/configure.log)"
t0=$(date +%s); cmake --build build -j"$CORES" > "$OUT/build.log" 2>&1 || fail "build ($OUT/build.log)"
echo "build: $(( $(date +%s) - t0 )) s, $(grep -c 'warning:' "$OUT/build.log") warnings, $(ls build | grep -c -- '-tbgen$') tbgen binaries"
if [ -f src/repair_par_test.cpp ]; then
    g++ -O2 -std=gnu++23 -march=native -Isrc src/repair_par_test.cpp -o "$OUT/repair_par_test" || fail "repair_par_test compile"
    "$OUT/repair_par_test" 5000000 40 1 2 4 "$CORES" > "$OUT/repair_par_test.log" 2>&1 || fail "repair_par_test ($OUT/repair_par_test.log)"
    echo "repair_par_test: ok ($(tail -1 "$OUT/repair_par_test.log"))"
fi

compare() {  # name, rules, probe command...
    local n=$1 g=$2; shift 2
    "$@" $(cat "$OUT/fens.txt") | python3 -I "$HERE/norm.py" > "$OUT/got-$n.txt"
    if cmp -s "$OUT/got-$n.txt" "$OUT/ref-$g.txt"; then echo "values $n: 1500 positions, $(grep -c '^  ' "$OUT/got-$n.txt") moves, identical to the full store"
    else fail "values $n differ: diff $OUT/got-$n.txt $OUT/ref-$g.txt"; fi
}
P=$OUT/proj; mkdir -p "$P/src"
cmake --install build --prefix "$P/toolchain" > "$OUT/install.log" 2>&1 || fail "install"
cp examples/solving_6x6/CMakeLists.txt "$P/"
echo 'egdb_databases(RULES international checkers OBJECTIVES standard giveaway breakthrough BOARDS 6x6 PIECES 7)' > "$P/src/CMakeLists.txt"
cmake -S "$P" -B "$P/build" -DEGDB_CORES="$CORES" > "$OUT/db-configure.log" 2>&1 || fail "database configure ($OUT/db-configure.log)"
t0=$(date +%s); cmake --build "$P/build" > "$OUT/db-build.log" 2>&1 || fail "database build ($OUT/db-build.log)"
echo "stores: 6 databases up to 7 pieces in $(( $(date +%s) - t0 )) s, $(ls "$P"/build/*/log/ver/*.ok 2>/dev/null | wc -l) materials verified by tbver, $(ls "$P"/build/*/log/*/*.fail 2>/dev/null | wc -l) failures"
ctest --test-dir "$P/build" -j"$CORES" > "$OUT/ctest.log" 2>&1 || fail "ctest ($OUT/ctest.log)"
echo "ctest: $(grep 'tests passed' "$OUT/ctest.log")"
for g in international checkers; do
    compare "$g-tbgen-probe" $g "$P/toolchain/bin/$g-6x6-tbgen" probe "$P/build/$g-6x6"
    [ -x "$P/toolchain/bin/$g-6x6-tbprobe" ] && compare "$g-tbprobe" $g "$P/toolchain/bin/$g-6x6-tbprobe" "$P/build/$g-6x6"
done
echo GREEN
