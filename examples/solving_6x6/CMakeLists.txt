#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

# A database project: the 6x6 games, both rules, every objective. What to build is in src/CMakeLists.txt; the toolchain
# is installed beside src/ (toolchain/, not under build/, so that `rm -rf build` keeps it):
#   cmake --install <egdb-draughts build> --prefix toolchain
#   cmake -B build                   configure: the materials and their memory needs, the Snakemake config
#   cmake --build build              every database (again: checks that all is done)
#   ctest --test-dir build -j 10     the integrity of every probe file (not built yet: skipped)
cmake_minimum_required(VERSION 3.30)
project(solving_6x6 NONE)
find_package(egdb 0.1 REQUIRED HINTS "${CMAKE_SOURCE_DIR}/toolchain" NO_DEFAULT_PATH)
enable_testing()
add_subdirectory(src)
