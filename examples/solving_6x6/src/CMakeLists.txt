#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

# Six databases: international draughts and English checkers on 6x6, each with the standard objective (no moves
# loses), giveaway (no moves wins) and breakthrough (the first promotion wins), every material of the games that start
# with 6 men a side (6v6: at most 6 pieces against at most 6). Each is named after its toolchain, e.g.
# checkers-giveaway-6x6, and is built into build/<name>/.
egdb_databases(
    RULES international checkers
    OBJECTIVES standard giveaway breakthrough
    BOARDS 6x6
    PIECES 6v6
)
