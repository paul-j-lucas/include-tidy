/*
**      include-tidy -- #include tidier
**      src/symbol.h
**
**      Copyright (C) 2026-2027  Paul J. Lucas
**
**      This program is free software: you can redistribute it and/or modify
**      it under the terms of the GNU General Public License as published by
**      the Free Software Foundation, either version 3 of the License, or
**      (at your option) any later version.
**
**      This program is distributed in the hope that it will be useful,
**      but WITHOUT ANY WARRANTY; without even the implied warranty of
**      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**      GNU General Public License for more details.
**
**      You should have received a copy of the GNU General Public License
**      along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef tidy_symbol_h
#define tidy_symbol_h

/**
 * @file
 * Declares structures and functions for keeping track of symbols referenced.
 */

// local
#include "pjl_config.h"
#include "hash_table.h"
#include "source.h"

/**
 * @defgroup tidy-symbols-group Symbols
 * Structures and functions for keeping track of symbols referenced.
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct tidy_symbol tidy_symbol;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A symbol referenced in a translation unit.
 */
struct tidy_symbol {
  /**
   * The Unified Symbol Resolution (USR) string of the symbol used as a unique
   * key since C++ allows overloaded functions and specialized templates.
   */
  char const *key;

  /**
   * The symbol name without signature (for functions or operators, e.g.,
   * `sqrt`) or template parameters (e.g., `std::set`) used in `#include`
   * comments.
   *
   * @note In C++, this is not guaranteed to be unique due to overloaded
   * functions and specialized templates; hence the need for \ref key.
   */
  char const *name;

  unsigned    ref_count;                ///< Number of times referenced.
};

////////// extern functions ///////////////////////////////////////////////////

/**
 * Initializes the internal set of all symbols in the translation unit.
 *
 * @param source The source file being tidied.
 */
void source_symbols( tidy_source const *source );

/**
 * Compares two \ref tidy_symbol objects by \ref tidy_symbol::key "key".
 *
 * @param i_sym The first symbol.
 * @param j_sym The second symbol.
 * @return Returns a number less than 0, 0, or greater than 0 if the key of \a
 * i_sym is less than, equal to, or greater than the key of \a j_sym,
 * respectively.
 */
NODISCARD
int symbol_cmp_by_key( tidy_symbol const *i_sym, tidy_symbol const *j_sym );

/**
 * Calculates the hash of \a sym.
 *
 * @param sym The tidy_symbol to calculate the hash for.
 * @return Returns said hash.
 */
NODISCARD
ht_hash_val_t symbol_hash( tidy_symbol const *sym );

/**
 * Initializes the internal set of all symbols in the translation unit.
 *
 * @note This function must be called exactly once.
 */
void symbols_init( void );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_symbol_h */
/* vim:set et sw=2 ts=2: */
