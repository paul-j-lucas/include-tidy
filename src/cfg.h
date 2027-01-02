/*
**      include-tidy -- #include tidier
**      src/cfg.h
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

#ifndef tidy_cfg_h
#define tidy_cfg_h

/**
 * @file
 * Declares functions for reading and querying an **include-tidy**
 * configuration file.
 */

// local
#include "pjl_config.h"
#include "include.h"
#include "source.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/// @endcond

/**
 * @defgroup config-file-group Configuration File
 * Functions to read an **include-tidy** configuration file and look-up
 * information specified therein.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Gets the relative path of the proxy header for the header having \a
 * rel_path.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      [pjl_config.h]
 *      proxy-includes = [
 *        "attribute.h",
 *        "config.h"
 *      ]
 *
 * the proxy header for `attribute.h` and `config.h` is `pjl_config.h` meaning
 * that all symbols declared in either of those headers are considered declared
 * in `pjl_config.h` instead.  Therefore, if a source file includes
 * `pjl_config.h`, it does not need to include any header for which it is a
 * proxy.
 * @endparblock
 *
 * @param rel_path The relative path of the header to get the proxy for.
 * @return Returns the relative path of the proxy header for \a rel_path or
 * NULL if none.
 */
NODISCARD
char const* cfg_header_get_proxy( char const *rel_path );

/**
 * Set various attributes of \a include based on configuration settings.
 *
 * @param include The tidy_include to set the attributes of.
 */
void cfg_include_set_attr( tidy_include *include );

/**
 * Reads an **include-tidy** configuration file, if any.
 *
 * @note This function must be called at most once.
 */
void cfg_init( void );

/**
 * Gets whether \a rel_path refers to a standard C, C++, POSIX, BSD, or Linux
 * include file.
 *
 * @param rel_path The relative path of an include file, e.g., `"stdio.h"` or
 * `"sys/wait.h"`.
 * @param lang The language of the source file being tidied.
 * @return Returns `true` only if \a rel_path refers to a standard include
 * file.
 */
NODISCARD
bool cfg_is_standard_include( char const *rel_path, enum CXLanguageKind lang );

/**
 * Gets whether \a path should be ignored.
 *
 * @param path The path to check.
 * @param passoc_rel_path A pointer to receive \a path's associated header's
 * path, if any.
 * @return Returns `true` only if \a path should be ignored.
 */
NODISCARD
bool cfg_path_is_ignored( char const *path, char const **passoc_rel_path );

/**
 * Gets the header file that \a sym_name maps to, if any.
 *
 * @param source The source file being tidied.
 * @param sym_name The symbol name.
 * @return Returns said header file or NULL if none.
 */
NODISCARD
CXFile cfg_symbol_get_include( tidy_source const *source,
                               char const *sym_name );

/**
 * Gets whether \a sym_name should be ignored.
 *
 * @param sym_name The symbol name to check.
 * @param source_rel_path The path of the source file being tidied.
 * @return Returns `true` only if \a sym_name should be ignored.
 */
NODISCARD
bool cfg_symbol_is_ignored( char const *sym_name, char const *source_rel_path );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_cfg_h */
/* vim:set et sw=2 ts=2: */
