/*
**      include-tidy -- #include tidier
**      src/cli_sources.h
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

#ifndef tidy_cli_sources_h
#define tidy_cli_sources_h

/**
 * @file
 * Declares functions for creating tidy_source objects.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "array.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

/// @endcond

/**
 * @defgroup cli-sources-group Command-Line Sources
 * Functions for creating tidy_source objects.
 * @{
 */

/////////// extern functions //////////////////////////////////////////////////

/**
 * Creates a tidy_source object for each source file given in \a argv and adds
 * them to \a rv_sources.
 *
 * @remarks
 * @parblock
 * Source files, `-x`/`--language` options and their values, and `--` are
 * removed from \a argv (in place) leaving only the options for libclang.
 * Source files may appear anywhere in \a argv.
 *
 * An argument is a source file if it doesn't start with `-`, has a recognized
 * source file extension (or a `-x`/`--language` option is in effect), and
 * isn't the argument of an option like `-include` or `-o`.  Every argument
 * after `--` is a source file regardless.
 *
 * A `-x`/`--language` option applies to every source file that follows it.
 * @endparblock
 *
 * @param argc The command-line argument count from `main()`.
 * @param argv The command-line argument values from `main()`.
 * @param rv_sources An array to receive the tidy_source files to be tidied.
 * @return Returns \a argc without all the source files, language options, and
 * `--`.
 *
 * @sa is_source_arg()
 * @sa move_tidy_args()
 * @sa source_add()
 * @sa sources_from_file()
 */
NODISCARD
int sources_from_argv( int argc, char const *argv[], array_t *rv_sources );

/**
 * Creates a tidy_source object for each source file path read from \a
 * file_path (or standard input if `-`) and adds it them to \a rv_sources.
 * Blank lines are skipped.
 *
 * @param file_path The path of the text file containing paths of source files
 * to be tidied, one per line.  If `-`, standard input is read.
 * @param x_lang The language specified by the most recent `-x`/`--language`
 * option, if any.
 * @param rv_sources An array to receive the tidy_source files to be tidied.
 *
 * @sa source_add()
 * @sa sources_from_argv()
 */
void sources_from_file( char const *file_path, enum CXLanguageKind x_lang,
                        array_t *rv_sources );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_cli_sources_h */
/* vim:set et sw=2 ts=2: */
