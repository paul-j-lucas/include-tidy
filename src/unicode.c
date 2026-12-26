/*
**      PJL Library
**      src/unicode.c
**
**      Copyright (C) 2015-2026  Paul J. Lucas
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

/**
 * @file
 * Defines functions for working with Unicode characters.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "unicode.h"
#include "util.h"

/**
 * @addtogroup unicode-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

#define CP_SURROGATE_HIGH_START   0x00D800u /**< Unicode surrogate high. */
#define CP_SURROGATE_LOW_END      0x00DFFFu /**< Unicode surrogate low. */
#define CP_VALID_MAX              0x10FFFFu /**< Maximum valid code-point. */

////////// extern functions ///////////////////////////////////////////////////

unsigned utf32c_8c( char32_t cp, char8_t rv_u8c[static UTF8_CHAR_SIZE_MAX] ) {
  static unsigned const START_2_BITS = 0xC0u;  // 11000000
  static unsigned const START_3_BITS = 0xE0u;  // 11100000
  static unsigned const START_4_BITS = 0xF0u;  // 11110000
  static unsigned const CONT_BITS    = 0x80u;  // 10000000
  static unsigned const CONT_MASK    = 0x3Fu;  // 00111111

  if ( cp < 0x80u ) {                   // 0xxxxxxx
    rv_u8c[0] = STATIC_CAST( char8_t, cp );
    return 1;
  }

  if ( cp < 0x800u ) {                  // 110xxxxx 10xxxxxx
    rv_u8c[0] = STATIC_CAST( char8_t, START_2_BITS |  (cp >>  6)              );
    rv_u8c[1] = STATIC_CAST( char8_t, CONT_BITS    | ( cp        & CONT_MASK) );
    return 2;
  }

  if ( cp < 0x10000u ) {                // 1110xxxx 10xxxxxx 10xxxxxx
    if ( cp >= CP_SURROGATE_HIGH_START && cp <= CP_SURROGATE_LOW_END )
      return 0;                         // LCOV_EXCL_LINE
    rv_u8c[0] = STATIC_CAST( char8_t, START_3_BITS |  (cp >> 12)              );
    rv_u8c[1] = STATIC_CAST( char8_t, CONT_BITS    | ((cp >>  6) & CONT_MASK) );
    rv_u8c[2] = STATIC_CAST( char8_t, CONT_BITS    | ( cp        & CONT_MASK) );
    return 3;
  }

  if ( cp <= CP_VALID_MAX ) {           // 11110xxx 10xxxxxx 10xxxxxx 10xxxxxx
    rv_u8c[0] = STATIC_CAST( char8_t, START_4_BITS |  (cp >> 18)              );
    rv_u8c[1] = STATIC_CAST( char8_t, CONT_BITS    | ((cp >> 12) & CONT_MASK) );
    rv_u8c[2] = STATIC_CAST( char8_t, CONT_BITS    | ((cp >>  6) & CONT_MASK) );
    rv_u8c[3] = STATIC_CAST( char8_t, CONT_BITS    | ( cp        & CONT_MASK) );
    return 4;
  }

  return 0;                             // LCOV_EXCL_LINE
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
