/*
**      include-tidy -- #include tidier
**      src/compiler.c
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

/**
 * @file
 * Defines macros and functions for working with the underlying C or C++
 * compiler.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "cli_options.h"
#include "array.h"
#include "path_util.h"
#include "print.h"
#include "str_util.h"
#include "test_util.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>                     /* for exit() */
#include <string.h>                     /* for str...() */
#include <sys/wait.h>
#include <sysexits.h>

/// @endcond

/**
 * @addtogroup compiler-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

/**
 * When given the `-v` (verbose) option, both `clang` and `gcc` emit this line
 * followed by a list of default system include search paths.
 *
 * @sa compiler_get_include_paths()
 * @sa #COMPILER_SEARCH_END
 */
#define COMPILER_SEARCH_START  "#include <...> search starts here:"

/**
 * When given the `-v` (verbose) option, both `clang` and `gcc` emit this line
 * following a list of default system include search paths.
 *
 * @sa compiler_get_include_paths()
 * @sa #COMPILER_SEARCH_START
 */
#define COMPILER_SEARCH_END    "End of search list."

/////////// local functions ///////////////////////////////////////////////////

/**
 * Gets the index within \a argv to insert include-path options.
 *
 * @param argv An array of command-line options.
 * @return Returns said index.
 */
NODISCARD
static unsigned argv_get_include_index( array_t *argv ) {
  assert( argv != NULL );

  size_t const argc = argv->len;
  unsigned first_arg_after = 0;
  char const *long_opt = NULL;

  for ( size_t i = 0; i < argc; ++i ) {
    char const *argv_i = *(char const**)array_at_nc( argv, i );

    if ( STRNCMPLIT( argv_i, "-I" ) == 0 ) {
      if ( argv_i[2] == '\0' ) {       // -I <dir>
        if ( ++i >= argc )
          goto short_opt_requires_argument;
        argv_i = *(char**)array_at_nc( argv, i );
        if ( !cli_is_opt_arg( argv_i ) )
          goto short_opt_requires_argument;
      }
      first_arg_after = STATIC_CAST( unsigned, i ) + 1;
      continue;
    }

    static char const *const LONG_INCLUDE_OPTIONS[] = {
      "--include-directory-after",
      "--include-directory",
      "-isystem-after",
      "-cxx-isystem",
      "-idirafter",
      "-isystem",
      "-iquote",
    };

    FOREACH_ARRAY_ELEMENT( char const*, popt, LONG_INCLUDE_OPTIONS ) {
      long_opt = *popt;
      size_t const opt_len = strlen( long_opt );
      if ( strncmp( argv_i, long_opt, opt_len ) == 0 ) {
        char const *const argv_rest = argv_i + opt_len;
        char const *opt_arg = NULL;

        switch ( argv_rest[0] ) {
          case '\0':                    // --<long_opt> <dir>
            if ( ++i >= argc )
              goto long_opt_requires_argument;
            opt_arg = *(char**)array_at_nc( argv, i );
            break;
          case '=':                     // --<long_opt>=<dir>
            opt_arg = argv_rest + 1;
            break;
          default:                      // --<long_opt><dir>
            opt_arg = argv_rest;
            break;
        } // switch

        if ( !cli_is_opt_arg( opt_arg ) )
          goto long_opt_requires_argument;
        first_arg_after = STATIC_CAST( unsigned, i ) + 1;
      }
    } // for
  } // for

  return first_arg_after;

long_opt_requires_argument:
  assert( long_opt != NULL );
  fatal_error( EX_USAGE,
    "\"%s%s\" requires an argument\n",
    long_opt[0] == '-' ? "" : "--", long_opt
  );

short_opt_requires_argument:
  fatal_error( EX_USAGE, "\"-I\" requires an argument\n" );
}

/////////// extern functions //////////////////////////////////////////////////

void compiler_get_include_paths( array_t *argv, char const *compiler_path,
                                 char const *lang ) {
  assert( argv != NULL );
  assert( compiler_path != NULL );
  assert( lang != NULL );

  static char const COMMAND[] =
    "%s"          // compiler path
    " -E"         // run only the preprocessor stage
    " -v"         // show verbose output
    " -x%s"       // set language: c or c++
    " -"          // read from stdin
    " </dev/null" // set stdin to /dev/null
    " 2>&1";      // redirect stderr to stdout

  char *command = NULL;
  asprintf_or_exit( &command, COMMAND, compiler_path, lang );

  FILE *const fcompiler = popen( command, "r" );
  free( command );
  if ( fcompiler == NULL )
    goto error;                         // LCOV_EXCL_LINE

  bool      found_search_start = false;
  bool      found_search_end = false;
  char     *line_buf = NULL;
  size_t    line_cap = 0;

  while ( getline( &line_buf, &line_cap, fcompiler ) != -1 ) {
    if ( strcmp( line_buf, COMPILER_SEARCH_START "\n" ) == 0 ) {
      found_search_start = true;
      break;
    }
  } // while
  if ( !found_search_start )
    goto done;

  size_t  isystem_argi = argv_get_include_index( argv );
  ssize_t line_len;

  while ( (line_len = getline( &line_buf, &line_cap, fcompiler )) != -1 ) {
    if ( strcmp( line_buf, COMPILER_SEARCH_END "\n" ) == 0 ) {
      found_search_end = true;
      break;
    }

#ifdef __APPLE__
    // On macOS, the C compiler's include search paths include frameworks
    // directories denoted by having paths followed by " (framework
    // directory)".  These don't contain .h files directly, so there's no point
    // in including them.
    static char FRAMEWORK_DIR[] = "(framework directory)\n";
    if ( str_ends_with( line_buf, FRAMEWORK_DIR, STRLITLEN( FRAMEWORK_DIR ) ) )
      continue;
#endif /* __APPLE__ */

    char const *const include_path =
      strn_trim( line_buf, STATIC_CAST( size_t, line_len ) );
    if ( unlikely( path_is_relative( include_path ) ) )
      continue;                         // LCOV_EXCL_LINE

    char *new_arg = NULL;
    asprintf_or_exit( &new_arg, "-isystem%s", include_path );
    *(char**)array_insert( argv, isystem_argi++, 1 ) = new_arg;
  } // while

done:
  free( line_buf );

  // To prevent a SIGPIPE, drain the pipe by reading any remaining output.
  char drain_buf[ BUFSIZ ];
  while ( fread( drain_buf, 1, sizeof drain_buf, fcompiler ) > 0 )
    ;

  int status = pclose( fcompiler );
  if ( status == -1 )
    goto error;                         // LCOV_EXCL_LINE

  if ( WIFEXITED( status ) ) {
    status = WEXITSTATUS( status );
    switch ( status ) {
      case 0:
        if ( !found_search_start ) {
          print_warning(
            "\"" COMPILER_SEARCH_START "\" not found in \"%s\" output\n",
            compiler_path
          );
        }
        else if ( !found_search_end ) {
          print_warning(
            "\"" COMPILER_SEARCH_END "\" not found in \"%s\" output\n",
            compiler_path
          );
        }
        return;
      case 127:                         // POSIX shell "file not found"
        errno = ENOENT;
        goto error;
      default:
        // LCOV_EXCL_START
        fatal_error( EX_UNAVAILABLE,
          "\"%s\": invocation failed with status %d\n", compiler_path, status
        );
        // LCOV_EXCL_STOP
    } // switch
  }

  // LCOV_EXCL_START
  if ( WIFSIGNALED( status ) ) {
    int const sig = WTERMSIG( status );
    fatal_error( EX_UNAVAILABLE,
      "shell executing \"%s\" killed by signal %d: %s\n",
      compiler_path, sig, strsignal( sig )
    );
  }
  else {
    fatal_error( EX_UNAVAILABLE,
      "shell executing \"%s\" terminated abnormally\n",
      compiler_path
    );
  }
  // LCOV_EXCL_STOP

error:
  fatal_error( EX_UNAVAILABLE,
    "\"%s\": invocation failed: %s\n",
    compiler_path, tidy_strerror( "process error" )
  );
}

bool compiler_is_opt_file_arg( char const *opt ) {
  assert( opt != NULL );

  static char const *const FILE_ARG_OPTIONS[] = {
    "-imacros",
    "-include",
    "-include-pch",
    "-MF",
    "-MJ",
    "-MQ",
    "-MT",
    "-o",
    "--output",
    "-Xassembler",
    "-Xclang",
    "-Xlinker",
    "-Xpreprocessor",
  };

  FOREACH_ARRAY_ELEMENT( char const*, popt, FILE_ARG_OPTIONS ) {
    if ( strcmp( opt, *popt ) == 0 )
      return true;
  } // for

  return false;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
