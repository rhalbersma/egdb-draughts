//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// The rules of prefill (grammar.hpp), checked at compile time:  g++ -std=c++23 -fsyntax-only prefill_test.cpp
#include "grammar.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

template<std::size_t N>
consteval auto filled(std::array<std::uint8_t, N> table)
{
        sl::prefill(table);
        return table;
}

using std::array, std::uint8_t;

// a gap takes the value next to it, the left one first
static_assert(filled(array<uint8_t, 4>{ 0, 8, 8, 1 }) == array<uint8_t, 4>{ 0, 0, 0, 1 });
static_assert(filled(array<uint8_t, 3>{ 8, 8, 1 }) == array<uint8_t, 3>{ 1, 1, 1 });
// or the right one if only that one repeats, or may come to
static_assert(filled(array<uint8_t, 4>{ 0, 8, 1, 1 }) == array<uint8_t, 4>{ 0, 1, 1, 1 });
static_assert(filled(array<uint8_t, 5>{ 0, 8, 1, 8, 1 }) == array<uint8_t, 5>{ 0, 1, 1, 1, 1 });
static_assert(filled(array<uint8_t, 5>{ 0, 0, 8, 1, 1 }) == array<uint8_t, 5>{ 0, 0, 0, 1, 1 });
// the narrowest class decides which values are allowed
static_assert(filled(array<uint8_t, 4>{ 4, 8, 5, 1 }) == array<uint8_t, 4>{ 4, 1, 1, 1 });
// with no allowed neighbour, a short gap stays open and a long one takes the preferred value that the table has
static_assert(filled(array<uint8_t, 6>{ 4, 7, 7, 7, 7, 7 }) == array<uint8_t, 6>{ 4, 7, 7, 7, 7, 7 });
static_assert(filled(array<uint8_t, 7>{ 4, 7, 7, 7, 7, 7, 7 }) == array<uint8_t, 7>{ 4, 1, 1, 1, 1, 1, 1 });
static_assert(filled(array<uint8_t, 8>{ 3, 4, 7, 7, 7, 7, 7, 7 }) == array<uint8_t, 8>{ 3, 4, 3, 3, 3, 3, 3, 3 });

int main() {}
