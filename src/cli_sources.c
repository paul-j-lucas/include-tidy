/*
**      include-tidy -- #include tidier
**      src/cli_sources.c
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
 * Defines functions for creating tidy_source objects.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "cli_sources.h"
#include "array.h"
#include "cli_util.h"
#include "compiler.h"
#include "lang.h"
#include "path_util.h"
#include "source.h"
#include "str_util.h"
#include "test_util.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sysexits.h>

/// @endcond

/**
 * @addtogroup cli-sources-group
 * @{
 */

/////////// local functions ///////////////////////////////////////////////////

/**
 * Gets whether \a arg is likely a source file as opposed to an option or an
 * option's argument.
 *
 * @remarks
 * @parblock
 * An argument is a source file only if _all_ of the following are true:
 *
 *  + It doesn't start with `-` (that includes `-` alone for standard input).
 *
 *  + The preceding argument isn't an option that takes a file as its argument
 *    (see compiler_is_opt_file_arg()).
 *
 *  + Either \a x_lang is not `CXLanguage_Invalid` (because a `-x`/`--language`
 *    option is in effect, in which case the extension, if any, doesn't matter)
 *    or \a arg has a recognized source file extension.
 *
 * @endparblock
 *
 * @note With a `-x`/`--language` option in effect, the argument of any option
 * that takes a separate argument that isn't in compiler_is_opt_file_arg()
 * (e.g., the `dir` in `-I dir`) would be mistaken for a source file.
 *
 * @param arg The command-line argument to check.
 * @param prev_arg The argument that preceded \a arg, if any.
 * @param x_lang The language set by the most recent `-x`/`--language` option,
 * if any.
 * @return Returns `true` only if \a arg is likely a source file.
 *
 * @sa compiler_is_opt_file_arg()
 */
NODISCARD
static bool is_source_arg( char const *arg, char const *prev_arg,
                           enum CXLanguageKind x_lang ) {
  assert( arg != NULL );

  if ( arg[0] == '-' || arg[0] == '\0' )
    return false;
  if ( prev_arg != NULL && compiler_is_opt_file_arg( prev_arg ) )
    return false;
  if ( x_lang != CXLanguage_Invalid )
    return true;
  char const *const ext = path_ext( arg );
  if ( ext == NULL )
    return false;
  enum CXLanguageKind ext_lang = lang_from_ext( ext );
  return ext_lang != CXLanguage_Invalid;
}

/**
 * Adds a tidy_source for \a source_path, deducing its language from \a x_lang
 * or, if that is `CXLanguage_Invalid`, from its extension.
 *
 * @param source_path The path of the source file to be tidied.
 * @param x_lang The language specified by the most recent `-x`/`--language`
 * option, if any.
 * @param rv_sources An array to receive the new tidy_source.
 */
static void source_add( char const *source_path, enum CXLanguageKind x_lang,
                        array_t *rv_sources ) {
  if ( x_lang == CXLanguage_Invalid ) {
    char const *const ext = path_ext( source_path );
    if ( ext == NULL ) {
      fatal_error( EX_USAGE,
        "\"%s\": can't deduce language without extension"
        "; use -x/--language\n", source_path
      );
    }
    x_lang = lang_from_ext( ext );
    if ( x_lang == CXLanguage_Invalid ) {
      fatal_error( EX_USAGE,
        "\"%s\": can't deduce language from extension"
        "; use -x/--language\n", source_path
      );
    }
  }

  tidy_source source = {
    .path = strdup_or_exit( path_no_dot_slash( source_path ) ),
    .lang = x_lang
  };
  *(tidy_source*)array_push_back( rv_sources ) = source;
}

/////////// extern functions //////////////////////////////////////////////////

int sources_from_argv( int argc, char const *argv[], array_t *rv_sources ) {
  assert( argc > 0 );
  assert( argv != NULL );
  assert( rv_sources != NULL );

  int new_argc = 1;
  char const *prev_arg = NULL;          // previous libclang argument, if any
  enum CXLanguageKind x_lang = CXLanguage_Invalid;

  for ( int i = 1; i < argc; ++i ) {
    if ( strcmp( argv[i], "--" ) == 0 ) {
      //
      // Everything after "--" is a source file, no matter what it looks like.
      //
      for ( ++i; i < argc; ++i )
        source_add( argv[i], x_lang, rv_sources );
      break;
    }

    char const *lang_value = argv_get_short_value( argc, argv, 'x', &i );
    if ( lang_value == NULL )
      lang_value = argv_get_long_value( argc, argv, "language", &i );
    if ( lang_value != NULL ) {
      MAYBE_UNUSED bool const is_lang_valid =
        lang_name_parse( lang_value, &x_lang );
      // Value of -x/--language was checked in move_tidy_args().
      assert( is_lang_valid );
      prev_arg = NULL;
      continue;
    }

    if ( is_source_arg( argv[i], prev_arg, x_lang ) ) {
      source_add( argv[i], x_lang, rv_sources );
      prev_arg = NULL;
      continue;
    }

    prev_arg = argv[i];
    argv[ new_argc++ ] = argv[i];
  } // for

  argv[ new_argc ] = NULL;
  return new_argc;
}

void sources_from_file( char const *file_path, enum CXLanguageKind x_lang,
                        array_t *rv_sources ) {
  assert( file_path != NULL );
  assert( rv_sources != NULL );

  bool const is_stdin = strcmp( file_path, "-" ) == 0;
  FILE *const fin = is_stdin ? stdin : fopen( file_path, "r" );
  if ( fin == NULL ) {
    fatal_error( EX_NOINPUT,
      "\"%s\": %s\n", file_path, tidy_strerror( "fopen failed" )
    );
  }

  char   *line = NULL;
  size_t  line_cap = 0;
  ssize_t line_len;

  while ( (line_len = getline( &line, &line_cap, fin )) != -1 ) {
    char const *const trimmed_line =
      strn_trim( line, STATIC_CAST( size_t, line_len ) );
    if ( trimmed_line[0] == '\0' )
      continue;
    char const *const path = path_no_dot_slash( trimmed_line );
    if ( path[0] != '\0' )
      source_add( path, x_lang, rv_sources );
  } // while

  free( line );
  if ( ferror( fin ) != 0 ) {
    // LCOV_EXCL_START
    fatal_error( EX_IOERR,
      "\"%s\": %s\n", is_stdin ? "<stdin>" : file_path,
      tidy_strerror( "getline failed" )
    );
    // LCOV_EXCL_STOP
  }
  if ( !is_stdin )
    fclose( fin );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
