/*
**      include-tidy -- #include tidier
**      src/compiler.h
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
**      along with this program.  If not, see <http
*/

#ifndef tidy_compiler_h
#define tidy_compiler_h

/**
 * @file
 * Declares functions for working with the underlying C or C++ compiler.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "array.h"

// standard
#include <stdbool.h>

/**
 * @defgroup compiler-group Compiler
 * Functions for working with the underlying C or C++ compiler.
 * @{
 */

/////////// extern functions //////////////////////////////////////////////////

/**
 * Calls the C or C++ compiler, either **clang**(1) or **gcc**(1), and parses
 * its verbose output to get the list of include search paths that are inserted
 * into \a argv.
 *
 * @param argv A pointer to command-line argument values. An argument of the
 * form <tt>-isystem</tt><i>path</i> is inserted for each search path.
 * @param compiler_path The path of the C or C++ compiler to use.
 * @param lang The language to get the search paths for: must be either `"c"`
 * or `"c++"`.
 */
void compiler_get_include_paths( array_t *argv, char const *compiler_path,
                                 char const *lang );

/**
 * Gets whether \a opt is a compiler option that takes its argument as a
 * separate command-line argument and whose argument is likely to be a file
 * that could be mistaken for a source file, e.g., `-include foo.h`.
 *
 * @remarks This is _not_ a list of all compiler options that take a separate
 * argument.  It's only those whose argument could look like a source file.
 * For example, `-I` isn't included since the argument of `-I` is a directory
 * that doesn't (normally) have a source file extension.
 *
 * @note If a compiler option that belongs here is missing, the worst that
 * happens is that its argument is treated as an additional source file.
 *
 * @param opt The command-line argument to check.
 * @return Returns `true` only if \a opt is such an option.
 */
NODISCARD
bool compiler_is_opt_file_arg( char const *opt );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_compiler_h */
/* vim:set et sw=2 ts=2: */
