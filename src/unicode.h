/*
**      PJL Library
**      src/unicode.h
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

#ifndef pjl_unicode_h
#define pjl_unicode_h

/**
 * @file
 * Declares macros, types, and functions for working with Unicode characters.
 */

// local
#include "pjl_config.h"                 /* must go first */

/// @cond DOXYGEN_IGNORE

// standard
#if defined(HAVE_CHAR8_T) || defined(HAVE_CHAR32_T)
# include <uchar.h>
#endif /* HAVE_CHAR8_T || HAVE_CHAR32_T */
#if !defined(HAVE_CHAR8_T) || !defined(HAVE_CHAR32_T)
# include <stdint.h>                    /* for uint*_t */
#endif /* HAVE_CHAR8_T || HAVE_CHAR32_T */

/// @endcond

/**
 * @defgroup unicode-group Unicode
 * Macros, types, and functions for working with Unicode characters.
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

#define UTF8_CHAR_SIZE_MAX        4     /**< Bytes needed for UTF-8 char. */

////////// typedefs ///////////////////////////////////////////////////////////

#ifndef HAVE_CHAR8_T
typedef uint_least8_t char8_t;          /**< Borrowed from C23. */
#endif /* HAVE_CHAR8_T */
#ifndef HAVE_CHAR32_T
typedef uint_least32_t char32_t;        /**< C11's `char32_t`. */
#endif /* HAVE_CHAR32_T */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Encodes a Unicode code-point into UTF-8.
 *
 * @param cp The Unicode code-point to encode.
 * @param rv_u8c A pointer to the start of a buffer to receive the UTF-8 bytes;
 * must be at least #UTF8_CHAR_SIZE_MAX long.  No NULL byte is appended.
 * @return Returns the number of bytes comprising \a rv_u8c only if \a cp is
 * valid or 0 if invalid.
 */
NODISCARD
unsigned utf32c_8c( char32_t cp, char8_t rv_u8c[static UTF8_CHAR_SIZE_MAX] );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* pjl_unicode_h */
/* vim:set et sw=2 ts=2: */
