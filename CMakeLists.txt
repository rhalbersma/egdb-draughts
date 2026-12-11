#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

cmake_minimum_required(VERSION 3.30)
project(egdb-draughts VERSION 0.1.0 LANGUAGES CXX)

# tabula (header-only board geometry), pinned: its main branch changes its API. To use local checkouts instead of fetching:
#   cmake -B build -DFETCHCONTENT_SOURCE_DIR_TABULA=/path/to/tabula -DFETCHCONTENT_SOURCE_DIR_XSTD-BITS=/path/to/xstd-bits
include(FetchContent)
FetchContent_Declare(
    tabula
    GIT_REPOSITORY https://github.com/rhalbersma/tabula.git
    GIT_TAG 9ef96c9a9a3c4758ce0e83050e2240adc7d9465c    # 2026-11-08: the grids/ API (main moved to boards as values)
    EXCLUDE_FROM_ALL                    # header-only: nothing of it in the toolchain's install
)
# xstd-bits (header-only bitsets, used as bitboards by egdb_fast); it pulls in xstd-ints and xstd-misc
# itself and needs the Boost.Container headers (find_package(boost_container CONFIG)).
FetchContent_Declare(
    xstd-bits
    GIT_REPOSITORY https://github.com/rhalbersma/xstd-bits.git
    GIT_TAG 32bf9ed1e41d6bacdc471960a244c2ce5395cfe9    # 2026-11-29
    EXCLUDE_FROM_ALL                    # header-only: nothing of it in the toolchain's install
)
# Boost from source (1.89: Boost.Hash2, for the XXH64 at the end of tbgen's probe files, and Boost.Container). Its
# tarball (98 MB) is kept in EGDB_DOWNLOAD_DIR, outside the build tree: a build from scratch (rm -rf build) unpacks it
# again but does not download it again (the hash is the one Boost publishes beside the tarball)
# (file(DOWNLOAD) skips a file that is there with the right hash; FetchContent itself would download into the build
# tree every time)
set(EGDB_DOWNLOAD_DIR "${PROJECT_SOURCE_DIR}/.downloads" CACHE PATH "the downloaded tarballs, kept across build trees")
set(_boost_hash SHA256=67acec02d0d118b5de9eb441f5fb707b3a1cdd884be00ca24b9a73c995511f74)
set(_boost_tarball "${EGDB_DOWNLOAD_DIR}/boost-1.89.0-cmake.tar.xz")
file(DOWNLOAD https://github.com/boostorg/boost/releases/download/boost-1.89.0/boost-1.89.0-cmake.tar.xz
     "${_boost_tarball}" EXPECTED_HASH ${_boost_hash} SHOW_PROGRESS STATUS _boost_status)
list(GET _boost_status 0 _boost_code)
if(NOT _boost_code EQUAL 0)
    message(FATAL_ERROR "Boost: download into ${_boost_tarball} failed: ${_boost_status}")
endif()
set(BOOST_INCLUDE_LIBRARIES hash2 container)
set(BOOST_SKIP_INSTALL_RULES OFF)        # xstd-bits exports its targets, and with them Boost::container
FetchContent_Declare(
    Boost
    URL "${_boost_tarball}"
    URL_HASH ${_boost_hash}
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(Boost)
# xstd-bits asks for find_package(boost_container CONFIG): the fetched Boost's target answers it
file(WRITE ${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/boost_container-config.cmake "")
FetchContent_MakeAvailable(tabula xstd-bits)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# simple version: std::map per material balance, forward iteration per ply
add_executable(egdb src/egdb.cpp)
target_link_libraries(egdb PRIVATE tabula::tabula)
target_compile_features(egdb PRIVATE cxx_std_23)
target_compile_options(egdb PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow>
)

# fast version: xstd::bit_fixed_set bitboards, compact combinatorial indexing, retrograde analysis, OpenMP
find_package(OpenMP REQUIRED)
add_executable(egdb_fast src/egdb_fast.cpp)
target_link_libraries(egdb_fast PRIVATE tabula::tabula xstd::bits OpenMP::OpenMP_CXX)
target_compile_features(egdb_fast PRIVATE cxx_std_23)
target_compile_options(egdb_fast PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wshadow -march=native>
)

# the king index of a 6x6 slice: egdb_6x6's loops against xstd::bit_compress / bit_expand (PEXT / PDEP) and tables
add_executable(bench_index_6x6 strongly_solving_6x6/international/bench_index.cpp)
target_link_libraries(bench_index_6x6 PRIVATE xstd::bits)
target_compile_features(bench_index_6x6 PRIVATE cxx_std_23)
target_compile_options(bench_index_6x6 PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -march=native>
)

# The programs with men and kings (egdb_6x6, thompson86, tbgen) are built for one board and one rule set each. The board
# is any tabula draughts board (bitboards in blocks of 64 squares): width, height, the colour of a1 (PARITY 1: dark, the
# default; 0: light) and a LAKE of removed squares, or a tabula preset (BOARD tabula::draughts::mertens_cut_j10); the
# rules by -DEGDB_6X6_CHECKERS (0: international draughts, 1: English checkers). See src/egdb_6x6.cpp.
#   egdb_board(<target> <source> <width> <height> <checkers> [PARITY <0|1>] [LAKE <"h8"_sq,...>] [BOARD <type>])
find_library(ZSTD_LIBRARY zstd REQUIRED)
# std::execution::par runs on Intel TBB with GCC's standard library (without it, it silently runs sequentially)
find_package(TBB REQUIRED)
function(egdb_board target source width height checkers)
    cmake_parse_arguments(PARSE_ARGV 5 arg "" "PARITY;LAKE;BOARD" "")
    add_executable(${target} ${source})
    target_compile_definitions(${target} PRIVATE EGDB_WIDTH=${width} EGDB_HEIGHT=${height} EGDB_6X6_CHECKERS=${checkers})
    if(DEFINED arg_PARITY)
        target_compile_definitions(${target} PRIVATE EGDB_PARITY=${arg_PARITY})
    endif()
    if(DEFINED arg_LAKE)
        target_compile_definitions(${target} PRIVATE "EGDB_LAKE=${arg_LAKE}")
    endif()
    if(DEFINED arg_BOARD)
        target_compile_definitions(${target} PRIVATE EGDB_BOARD=${arg_BOARD})
    endif()
    target_link_libraries(${target} PRIVATE tabula::tabula xstd::bits OpenMP::OpenMP_CXX ${ZSTD_LIBRARY} TBB::tbb Boost::hash2 Boost::container)
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -march=native>
    )
endfunction()

# 6x6 international draughts with men and kings: slice databases built with leapfrog retrograde analysis
# (used to check "Strategie der 36 velden", see strategie_der_36_velden/), and the same engine with the rules of English
# checkers on the same 6x6 board
egdb_board(egdb_6x6 src/egdb_6x6.cpp 6 6 0)
egdb_board(egdb_6x6_checkers src/egdb_6x6.cpp 6 6 1)

# Thompson (1986, 1996) style builds on top of egdb_6x6's rules: one-sided files per material (White-to-move wins,
# Black-to-move losses) for dtm, dtc and dtz, bit planes per group (see thompson86/)
egdb_board(thompson86 thompson86/thompson86.cpp 6 6 0)

# ---------------------------------------------------------------- the toolchain
#
# tbgen and tbver (see tbgen/), a Syzygy (rtbgen) style builder and its verifier, and tbprobe, the lookup of positions in a
# store, are built once per rules, objective and board, and named as GCC names its cross compilers:
# <rules>[-<objective>]-<board>-tbgen (and -tbver, -tbprobe), e.g.
# international-6x6-tbgen, checkers-giveaway-6x6-tbgen, international-10x10-tbgen. The board part is what `<tool> board`
# prints (6x6, 8x8-p0: a1 light, 10x10-j10: without j10). EGDB_TOOLCHAINS picks the ones to build, as gcc's
# --enable-targets (default all; e.g. -DEGDB_TOOLCHAINS="international-6x6;checkers-breakthrough-6x6").
# `cmake --install build --prefix <database project>/toolchain` installs them with the Snakefile and the CMake package
# (find_package(egdb), egdb_databases()) for a database project (see databases/README.md).
#   egdb_toolchain(<rules> <objective> <board> <width> <height> [PARITY <0|1>] [LAKE ...] [BOARD <type>])
set(EGDB_TOOLCHAINS "all" CACHE STRING "the toolchains to build: all, or a list of <rules>[-<objective>]-<board>")
set_property(GLOBAL PROPERTY EGDB_BUILT_TOOLCHAINS "")
function(egdb_toolchain rules objective board width height)
    set(objectives standard giveaway breakthrough)
    list(FIND objectives ${objective} number)
    if(number LESS 0)
        message(FATAL_ERROR "egdb_toolchain: objective ${objective} is not one of ${objectives}")
    endif()
    if(objective STREQUAL "standard")
        set(prefix ${rules}-${board})
    else()
        set(prefix ${rules}-${objective}-${board})
    endif()
    if(NOT EGDB_TOOLCHAINS STREQUAL "all" AND NOT prefix IN_LIST EGDB_TOOLCHAINS)
        return()
    endif()
    if(rules STREQUAL "checkers")
        set(checkers 1)
    elseif(rules STREQUAL "international")
        set(checkers 0)
    else()
        message(FATAL_ERROR "egdb_toolchain: rules ${rules} is not international or checkers")
    endif()
    egdb_board(${prefix}-tbgen tbgen/tbgen.cpp ${width} ${height} ${checkers} ${ARGN})
    egdb_board(${prefix}-tbver tbgen/tbgen.cpp ${width} ${height} ${checkers} ${ARGN})
    egdb_board(${prefix}-tbprobe tbgen/tbgen.cpp ${width} ${height} ${checkers} ${ARGN})
    target_compile_definitions(${prefix}-tbgen PRIVATE EGDB_OBJECTIVE=${number})
    target_compile_definitions(${prefix}-tbver PRIVATE EGDB_OBJECTIVE=${number} EGDB_TBVER=1)
    target_compile_definitions(${prefix}-tbprobe PRIVATE EGDB_OBJECTIVE=${number} EGDB_TBPROBE=1)
    install(TARGETS ${prefix}-tbgen ${prefix}-tbver ${prefix}-tbprobe RUNTIME DESTINATION bin)
    set_property(GLOBAL APPEND PROPERTY EGDB_BUILT_TOOLCHAINS ${prefix})
endfunction()

# the 6x6 arsenal: both rules, every objective (standard: no moves loses; giveaway: no moves wins; breakthrough: the
# first promotion wins)
foreach(rules IN ITEMS international checkers)
    foreach(objective IN ITEMS standard giveaway breakthrough)
        egdb_toolchain(${rules} ${objective} 6x6 6 6)
    endforeach()
endforeach()
# the full boards: English checkers on 8x8 and international draughts on 10x10 (egdb_* for its perft and the slice
# solver that tbgen's checkall compares with)
egdb_board(egdb_8x8_checkers src/egdb_6x6.cpp 8 8 1)
egdb_board(egdb_10x10 src/egdb_6x6.cpp 10 10 0)
egdb_toolchain(checkers standard 8x8 8 8)
egdb_toolchain(international standard 10x10 10 10)
# a few boards of the kings-only sites, now with men: 8x8 with a1 light (the colouring of Italian and Spanish draughts,
# here with the checkers rules), 10x10 without j10 (Mertens; no colour mirror: both colours of every material), and a
# board with an odd side (6 wide, 5 high: the colour mirror is the reflection in the middle row)
egdb_toolchain(checkers standard 8x8-p0 8 8 PARITY 0)
egdb_toolchain(international standard 10x10-j10 10 10 BOARD tabula::draughts::mertens_cut_j10)
egdb_toolchain(international standard 6x5 6 5)
# more than 64 squares (bitboards of two blocks): Canadian draughts' 12x12 board with the international rules
egdb_toolchain(international standard 12x12 12 12 BOARD tabula::draughts::canadian)

# The default build is the toolchain: the tbgen, tbver and tbprobe above, nothing else. The research programs are built on
# request, one by one (--target egdb_6x6) or together (--target research)
set(EGDB_RESEARCH egdb egdb_fast bench_index_6x6 egdb_6x6 egdb_6x6_checkers thompson86 egdb_8x8_checkers egdb_10x10)
set_target_properties(${EGDB_RESEARCH} PROPERTIES EXCLUDE_FROM_ALL ON)
add_custom_target(research DEPENDS ${EGDB_RESEARCH})

# the package a database project finds (find_package(egdb HINTS <project>/toolchain)): egdb_databases() and the list of
# toolchains in this install, the Snakefile beside it, and the commit the tools were built from (a store records it)
get_property(EGDB_BUILT_TOOLCHAINS GLOBAL PROPERTY EGDB_BUILT_TOOLCHAINS)
execute_process(COMMAND git -C ${CMAKE_CURRENT_SOURCE_DIR} describe --always --dirty --abbrev=12
                OUTPUT_VARIABLE EGDB_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
include(CMakePackageConfigHelpers)
configure_file(cmake/egdbConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/egdbConfig.cmake @ONLY)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/egdbConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/egdbConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/egdbConfigVersion.cmake
              cmake/EgdbDatabases.cmake DESTINATION lib/cmake/egdb)
install(FILES tbgen/Snakefile DESTINATION share/egdb/tbgen)
install(FILES src/snakemake_plan.py DESTINATION share/egdb/src)
