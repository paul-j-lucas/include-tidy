/*
**      PJL Library
**      src/str_util.h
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

#ifndef pjl_str_util_h
#define pjl_str_util_h

/**
 * @file
 * Declares string utility functions.
 */

// local
#include "pjl_config.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <stdbool.h>
#include <string.h>

/// @endcond

/**
 * @defgroup str-util-group String Utility Functions
 * String utility functions.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Checks whether \a s is null: if so, returns the empty string.
 *
 * @param s The pointer to check.
 * @return If \a s is null, returns the empty string; otherwise returns \a s.
 *
 * @sa null_if_empty()
 */
NODISCARD
inline char const* empty_if_null( char const *s ) {
  return s == NULL ? "" : s;
}

/// @cond DOXYGEN_IGNORE
// LCOV_EXCL_START
NODISCARD
inline char* nonconst_empty_if_null( char *s ) {
  return CONST_CAST( char*, empty_if_null( s ) );
}
// LCOV_EXCL_STOP

#define empty_if_null(S)          NONCONST_OVERLOAD( empty_if_null, (S) )
/// @endcond

/**
 * Checks whether \a s is null, an empty string, or consists only of
 * whitespace.
 *
 * @param s The null-terminated string to check.
 * @return If \a s is either null or the empty string, returns NULL; otherwise
 * returns a pointer to the first non-whitespace character in \a s.
 *
 * @sa empty_if_null()
 * @sa null_or_empty()
 */
NODISCARD
inline char const* null_if_empty( char const *s ) {
  return s != NULL && *SKIP_WS( s ) == '\0' ? NULL : s;
}

/// @cond DOXYGEN_IGNORE
// LCOV_EXCL_START
NODISCARD
inline char* nonconst_null_if_empty( char *s ) {
  return CONST_CAST( char*, null_if_empty( s ) );
}
// LCOV_EXCL_STOP

#define null_if_empty(S)          NONCONST_OVERLOAD( null_if_empty, (S) )
/// @endcond

/**
 * Gets whether \a is is either NULL or empty.
 *
 * @param s The null-terminated string to check.
 * @return Returns `true` only if \a is either NULL or empty.
 *
 * @sa null_if_empty()
 */
NODISCARD
inline bool null_or_empty( char const *s ) {
  return s == NULL || s[0] == '\0';
}

/**
 * Calls **strdup**(3) and checks for failure.
 *
 * @remarks If memory allocation fails, prints an error message and exits.
 *
 * @param s The null-terminated string to duplicate.
 * @return Returns a copy of \a s.
 *
 * @sa strndup_or_exit()
 */
NODISCARD
char* strdup_or_exit( char const *s );

/**
 * Gets whether \a s ends with \a end.
 *
 * @param s The string to check.
 * @param end The end string.
 * @param end_len The length of \a end.
 * @return Returns `true` only if \a s ends with \a end.
 */
NODISCARD
inline bool str_ends_with( char const *s, char const *end, size_t end_len ) {
  size_t const s_len = strlen( s );
  return s_len >= end_len && strcmp( s + s_len - end_len, end ) == 0;
}

/**
 * Gets whether \a s is among \a strings.
 *
 * @param s The string to look for.
 * @param strings The NULL terminated array of strings to look at.
 * @return Returns the index of the matched value or -1 for none.
 *
 * @sa str_is_any_list()
 */
NODISCARD
int str_is_any( char const *s, char const *const strings[static 1] );

/**
 * Convenience macro for calling str_is_any() constructing a compound array of
 * string literals ending with NULL.
 *
 * @param S The string to look for.
 * @param ... The strings to look at.
 * @return Returns the index of the matched value or -1 for none.
 */
#define str_is_any_list(S,...)                                        \
  str_is_any( (S),                                                    \
              (char const*[]){ __VA_ARGS__ VA_OPT( (,), __VA_ARGS__ ) \
                               (void*)0 } )

/**
 * "Moves" the string pointed to by \a *ps by setting it to NULL, but returning
 * its former value.
 *
 * @param ps The pointer to the string pointer to move.
 * @return Returns the former value of \a *ps.
 */
NODISCARD
char const* str_move( char const **ps );

/// @cond DOXYGEN_IGNORE
// LCOV_EXCL_START
NODISCARD
inline char* nonconst_str_move( char **ps ) {
  return CONST_CAST( char*, str_move( CONST_CAST( char const**, ps ) ) );
}
// LCOV_EXCL_STOP

#define str_move(S)               NONCONST_OVERLOAD_P2P( str_move, (S) )
/// @endcond

/**
 * Calls **strndup**(3) and checks for failure.
 *
 * @remarks If memory allocation fails, prints an error message and exits.
 *
 * @param s The string to duplicate.
 * @param n The number of bytes of \a s to duplicate.
 * @return Returns a copy of \a s.
 *
 * @sa strdup_or_exit()
 */
NODISCARD
char* strndup_or_exit( char const *s, size_t n );

/**
 * Line **strrchr**(3) except takes \a s_len, the length of \a s.
 *
 * @param s The string to search.
 * @param s_len The length of \a s.
 * @param c The character to search for.
 * @return Returns a pointer to the last \a c in \a s (relative to \a s_len) or
 * NULL if \a s does not contain \a c (before \a s_len).
 */
NODISCARD
char const* strnrchr( char const *s, size_t s_len, int c );

/// @cond DOXYGEN_IGNORE
// LCOV_EXCL_START
NODISCARD
inline char* nonconst_strnrchr( char *s, size_t s_len, int c ) {
  return CONST_CAST( char*, strnrchr( s, s_len, c ) );
}
// LCOV_EXCL_STOP

#define strnrchr(S, S_LEN , C) \
  NONCONST_OVERLOAD( strnrchr, (S), (S_LEN), (C) )
/// @endcond

/**
 * Trims both leading and trailing whitespace from a string.
 *
 * @param s The string to trim whitespace from.
 * @param n The length of \a s.
 * @return Returns a pointer to within \a s having all whitespace trimmed.
 *
 * @warning If \a s starts with whitespace, the pointer returned is within \a
 * s. If \a s was dynamically allocated, \a s --- and not a pointer with \a s
 * --- must be freed.
 */
NODISCARD
char* strn_trim( char *s, size_t n );

/**
 * Like **strcmp**(3) except compares to _pointers_ to `char` pointers by the
 * string.
 *
 * @param i_ps The first pointer to string.
 * @param j_ps The second pointer to string.
 * @return Returns a number less than 0, 0, or greater than 0 if the first
 * string is less than, equal to, or greater than the second string,
 * respectively.
 */
NODISCARD
int str_ptr_cmp( char const *const *i_ps, char const *const *j_ps );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* pjl_str_util_h */
/* vim:set et sw=2 ts=2: */
