#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

# A database project in CMake's own terms. Its src/CMakeLists.txt says what to build:
#
#   egdb_databases(RULES international checkers OBJECTIVES standard giveaway breakthrough BOARDS 6x6 PIECES 6v6)
#   egdb_database(<name> RULES <rules> [OBJECTIVE <objective>] BOARD <board> PIECES <pieces> [GRANULARITY <g>]
#                 [POLICY <p>] [VER ON|OFF] [FULL ON|OFF])
#
# egdb_databases is the matrix: one database per rules x objective x board, named after its toolchain
# (<rules>[-<objective>]-<board>, e.g. checkers-giveaway-6x6). Every database is a directory of the build tree, its store
# (build/<name>/: dtm/, wdl/, log/, and what the configure step wrote), and gives:
#
#   options       VER (ON: tbver after every material), FULL (ON: the gens and vers read the full files of the materials
#                 they need, an intermediate removed once nothing needs it; OFF: they read the .dtm files, much slower).
#                 FULL ON builds only on verified files, so VER OFF needs FULL OFF
#   configure     `<toolchain>-tbgen configure`, once: the materials and their memory needs (configure-*.tsv), and the
#                 Snakemake config (config.yaml: the tools, the settings and the toolchain's commit)
#   targets       databases (the default: every database, one after another, each on the whole machine), <name> (one
#                 database), <name>.<material> (one material, and what it needs), clean (removes what the builds wrote,
#                 keeping the configuration)
#   tests         <name>.<material>: the integrity of its probe files (`tbgen check`: the tag and the XXH64), skipped
#                 while it is not built; label <name>. tbver, the integration test, runs inside the build
#
# The machine (cache variables, not in src/):
#   EGDB_MEMORY      the memory budget of the jobs together: MiB, or with a suffix (512M, 44G, 1T); 0: no budget;
#                    default 75 % of the physical memory (the rest for the page cache of the finished files)
#   EGDB_CORES       the jobs side by side (Snakemake's --cores; default: the logical cores)
#   EGDB_SNAKEMAKE   Snakemake (found on the PATH)
include_guard(GLOBAL)

cmake_host_system_information(RESULT _egdb_total_mb QUERY TOTAL_PHYSICAL_MEMORY)
cmake_host_system_information(RESULT _egdb_logical QUERY NUMBER_OF_LOGICAL_CORES)
set(EGDB_MEMORY "" CACHE STRING "memory budget: MiB, or 512M, 44G, 1T; 0 for none; empty: 75 % of the physical memory")
set(EGDB_CORES "${_egdb_logical}" CACHE STRING "jobs side by side (Snakemake's --cores)")
find_program(EGDB_SNAKEMAKE snakemake REQUIRED DOC "Snakemake (8 or 9)")

# EGDB_MEMORY in MiB (0: no budget)
function(_egdb_memory_mb out)
    if(EGDB_MEMORY STREQUAL "")
        math(EXPR mb "${_egdb_total_mb} * 3 / 4")
    elseif(EGDB_MEMORY MATCHES "^([0-9]+)([MmGgTt]?)(i?[Bb])?$")
        set(mb ${CMAKE_MATCH_1})
        string(TOUPPER "${CMAKE_MATCH_2}" unit)
        if(unit STREQUAL "G")
            math(EXPR mb "${mb} * 1024")
        elseif(unit STREQUAL "T")
            math(EXPR mb "${mb} * 1024 * 1024")
        endif()
    else()
        message(FATAL_ERROR "EGDB_MEMORY=${EGDB_MEMORY}: a number of MiB, or one with a suffix (512M, 44G, 1T), or 0")
    endif()
    if(mb GREATER _egdb_total_mb)
        message(WARNING "EGDB_MEMORY=${EGDB_MEMORY} is more than the physical memory (${_egdb_total_mb} MiB)")
    endif()
    set(${out} ${mb} PARENT_SCOPE)
endfunction()

function(_egdb_toolchain_name out rules objective board)
    if(objective STREQUAL "standard")
        set(${out} ${rules}-${board} PARENT_SCOPE)
    else()
        set(${out} ${rules}-${objective}-${board} PARENT_SCOPE)
    endif()
endfunction()

function(egdb_database name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "RULES;OBJECTIVE;BOARD;PIECES;GRANULARITY;POLICY;VER;FULL" "")
    foreach(required IN ITEMS RULES BOARD PIECES)
        if(NOT DEFINED arg_${required})
            message(FATAL_ERROR "egdb_database(${name}): ${required} is missing")
        endif()
    endforeach()
    if(NOT DEFINED arg_OBJECTIVE)
        set(arg_OBJECTIVE standard)
    endif()
    if(NOT DEFINED arg_GRANULARITY)
        set(arg_GRANULARITY auto)
    endif()
    if(NOT DEFINED arg_POLICY)
        set(arg_POLICY share)
    endif()
    if(NOT DEFINED arg_VER)
        set(arg_VER ON)
    endif()
    if(NOT DEFINED arg_FULL)
        set(arg_FULL ON)
    endif()
    if(arg_FULL AND NOT arg_VER)
        message(FATAL_ERROR "egdb_database(${name}): VER OFF needs FULL OFF (the full files are built on only once verified)")
    endif()
    _egdb_toolchain_name(toolchain ${arg_RULES} ${arg_OBJECTIVE} ${arg_BOARD})
    if(NOT toolchain IN_LIST EGDB_TOOLCHAINS)
        message(FATAL_ERROR "egdb_database(${name}): the toolchain ${toolchain} is not in ${EGDB_TOOLCHAIN_DIR} "
                            "(it has: ${EGDB_TOOLCHAINS}); build and install it from egdb-draughts")
    endif()
    set(tool "${EGDB_TOOLCHAIN_DIR}/bin/${toolchain}-tbgen")
    set(store "${CMAKE_BINARY_DIR}/${name}")
    file(MAKE_DIRECTORY "${store}")

    # configure: the materials and their needs, once per configure (again when the toolchain is installed anew)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tool}")
    if(arg_FULL)
        set(full 1)
    else()
        set(full 0)
    endif()
    foreach(granularity IN ITEMS material tempi)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env EGDB_FULL=${full} "${tool}" configure ${arg_PIECES} dtm ${granularity}
                        OUTPUT_FILE "${store}/configure-${granularity}.tsv" COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
    file(STRINGS "${store}/configure-material.tsv" lines REGEX "^[0-9][0-9]-")
    set(materials)
    set(positions 0)
    foreach(line IN LISTS lines)
        string(REPLACE "\t" ";" fields "${line}")
        list(GET fields 0 material)
        list(GET fields 2 n)
        list(APPEND materials ${material})
        math(EXPR positions "${positions} + ${n}")
    endforeach()
    list(LENGTH materials n_materials)
    _egdb_memory_mb(memory)
    if(arg_VER)
        set(ver 1)
    else()
        set(ver 0)
    endif()
    file(WRITE "${store}/config.yaml"
"# written by the configure step of ${CMAKE_SOURCE_DIR} (egdb_database ${name}); Snakemake reads it
engine: ${tool}
dir: ${store}
pieces: '${arg_PIECES}'
plan_dir: ${store}
memory: ${memory}
granularity: ${arg_GRANULARITY}
policy: ${arg_POLICY}
ver: ${ver}
full: ${full}
toolchain: ${EGDB_TOOLCHAIN_DIR}
toolchain_commit: ${EGDB_COMMIT}
")
    # Snakemake's options (--resources and --quiet take several values: a target goes before them, see goal below)
    set(options -s "${EGDB_SNAKEFILE}" --directory "${store}" --configfile "${store}/config.yaml" --cores ${EGDB_CORES}
                --keep-going --quiet rules)
    if(memory GREATER 0)
        list(APPEND options --resources mem_mb=${memory})
    endif()
    set(run "${EGDB_SNAKEMAKE}" ${options})
    message(STATUS "egdb ${name}: ${toolchain}, up to ${arg_PIECES} pieces, ${n_materials} materials, ${positions} positions per side to move")

    add_custom_target(${name} COMMAND ${run} USES_TERMINAL VERBATIM
                      COMMENT "${name}: ${n_materials} materials up to ${arg_PIECES} pieces")
    foreach(material IN LISTS materials)
        if(arg_VER)
            set(goal "${store}/log/ver/${material}.ok")
        else()
            set(goal "${store}/dtm/${material}.dtm" "${store}/wdl/${material}.wdl")
        endif()
        add_custom_target(${name}.${material} COMMAND "${EGDB_SNAKEMAKE}" ${goal} ${options} USES_TERMINAL VERBATIM
                          COMMENT "${name}: ${material} and the materials it needs")
        add_test(NAME ${name}.${material} COMMAND "${tool}" check "${store}" ${material})
        set_tests_properties(${name}.${material} PROPERTIES SKIP_RETURN_CODE 77 LABELS ${name})
    endforeach()
    set_property(DIRECTORY APPEND PROPERTY ADDITIONAL_CLEAN_FILES "${store}/dtm" "${store}/wdl" "${store}/log" "${store}/full" "${store}/.snakemake")

    # the default target: every database of the project, one after another (each on the whole machine)
    get_property(names GLOBAL PROPERTY EGDB_DATABASES)
    if(NOT names)
        cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _egdb_all)
    endif()
    set_property(GLOBAL APPEND PROPERTY EGDB_DATABASES ${name})
    set_property(GLOBAL PROPERTY EGDB_RUN_${name} "${run}")
endfunction()

function(_egdb_all)
    get_property(names GLOBAL PROPERTY EGDB_DATABASES)
    set(commands)
    foreach(name IN LISTS names)
        get_property(run GLOBAL PROPERTY EGDB_RUN_${name})
        list(APPEND commands COMMAND ${run})
    endforeach()
    list(JOIN names ", " list)
    add_custom_target(databases ALL ${commands} USES_TERMINAL VERBATIM COMMENT "databases: ${list}")
endfunction()

# the matrix: one database per rules x objective x board, each named after its toolchain; the other arguments as
# egdb_database's (PIECES, GRANULARITY, POLICY, VER, FULL)
function(egdb_databases)
    set(options PIECES GRANULARITY POLICY VER FULL)
    cmake_parse_arguments(PARSE_ARGV 0 arg "" "${options}" "RULES;OBJECTIVES;BOARDS")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "egdb_databases: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT arg_OBJECTIVES)
        set(arg_OBJECTIVES standard)
    endif()
    set(pass)
    foreach(option IN LISTS options)
        if(DEFINED arg_${option})
            list(APPEND pass ${option} ${arg_${option}})
        endif()
    endforeach()
    foreach(board IN LISTS arg_BOARDS)
        foreach(rules IN LISTS arg_RULES)
            foreach(objective IN LISTS arg_OBJECTIVES)
                _egdb_toolchain_name(name ${rules} ${objective} ${board})
                egdb_database(${name} RULES ${rules} OBJECTIVE ${objective} BOARD ${board} ${pass})
            endforeach()
        endforeach()
    endforeach()
endfunction()
