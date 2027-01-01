/*
**      include-tidy -- #include tidier
**      src/ipath.h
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

#ifndef tidy_ipath_h
#define tidy_ipath_h

/**
 * @file
 * Declares structures and functions for `-I` paths.
 */

// local
#include "pjl_config.h"
#include "strbuf.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <stdbool.h>
#include <stddef.h>

/// @endcond

/**
 * @defgroup tidy-ipaths-group Include Paths
 * Structures and functions for `-I` paths.
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct  tidy_ipath  tidy_ipath;

////////// structs ////////////////////////////////////////////////////////////

/**
 * An include path given via the `-I` command-line option.
 */
struct tidy_ipath {
  char   *abs_path;                     ///< The absolute path.
  size_t  abs_path_len;                 ///< Length of \ref abs_path.
};

////////// extern functions ///////////////////////////////////////////////////

/**
 * Adds \a include_path, if it exists, is a directory, and is not a duplicate,
 * to the global list of include (`-I`) paths.
 *
 * @param include_path The include path to add.
 */
void ipath_add( char const *include_path );

/**
 * Attempts to find \a rel_path among the global list of include (`-I`) paths.
 *
 * @param rel_path The relative path to find.
 * @param rv_abs_path_buf If found, receives the absolute path of \a rel_path.
 * May be NULL.
 * @return Returns `true` only if \a rel_path is found.
 */
NODISCARD
bool ipath_find( char const *rel_path, strbuf_t *rv_abs_path_buf );

/**
 * Relativizes \a abs_path against one of the global list of include (`-I`)
 * absolute paths.
 *
 * @par Example
 * If the option `-I/opt/local/libexec/llvm-21/include` were given and \a
 * abs_path were `/opt/local/libexec/llvm-21/include/clang-c/Index.h`, then
 * this function would return `clang-c/Index.h`.
 *
 * @param abs_path The absolute path of a file being included.
 * @return Returns the shortened path of \a abs_path relative to one of the
 * gloval list of include (`-I`) absolute paths.
 *
 * @note The caller is responsible for freeing the returned string.
 */
NODISCARD
char* ipath_relativize( char const *abs_path );

/**
 * Sets the first include path to \a include_path.
 *
 * @param include_path The include path to set.
 */
void ipath_set_first( char const *include_path );

/**
 * Initializes the global list of include (`-I`) paths.
 */
void ipaths_init( void );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_ipath_h */
/* vim:set et sw=2 ts=2: */
