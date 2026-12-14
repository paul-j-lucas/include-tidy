/*
**      include-tidy -- #include tidier
**      src/include-tidy.c
**
**      Copyright (C) 2026  Paul J. Lucas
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
 * Defines `main()`, a function for exit status, and global variables.
 */

// local
#include "pjl_config.h"
#include "include-tidy.h"
#include "array.h"
#include "cfg.h"
#include "cli_options.h"
#include "color.h"
#include "include.h"
#include "ipath.h"
#include "options.h"
#include "path_util.h"
#include "proxies.h"
#include "source.h"
#include "str_util.h"
#include "symbol.h"
#include "util.h"
#include "verbose.h"

// system
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sysexits.h>

////////// enums //////////////////////////////////////////////////////////////

/**
 * **include-tidy**-specific exit status codes.
 */
enum {
  TIDY_EX_VIOLATIONS          = 1,      ///< One or more violations.
  TIDY_EX_NO_VIOLATIONS_ERROR = 2       ///< No violations, but error anyway.
};

////////// extern variables ///////////////////////////////////////////////////

/// @cond DOXYGEN_IGNORE
/// Otherwise Doxygen generates two entries.

char const   *prog_name;

/// @endcond

////////// local functions ////////////////////////////////////////////////////

/**
 * Initializes testing.
 *
 * @param env_var The name of the environment variable containing a test format
 * string (case sensitive) to parse.
 */
static void test_init( char const *env_var ) {
  char const *const value = empty_if_null( getenv( env_var ) );
  if ( !opt_test_parse( value ) ) {
    // LCOV_EXCL_START
    fatal_error( EX_USAGE,
      "\"%s\": invalid value for %s; must be [" OPT_TEST_ALL "]|*|-\n",
      value, env_var
    );
    // LCOV_EXCL_STOP
  }
}

/**
 * Gets the status **include-tidy** should exit with.
 *
 * @param violations_count The number of violations.
 * @return Returns said exit status.
 */
NODISCARD
static int tidy_status( unsigned violations_count ) {
  if ( opt_error != TIDY_ERROR_NEVER ) {
    if ( violations_count > 0 )
      return TIDY_EX_VIOLATIONS;
    if ( opt_error == TIDY_ERROR_ALWAYS )
      return TIDY_EX_NO_VIOLATIONS_ERROR;
  }
  return EX_OK;
}

////////// extern functions ///////////////////////////////////////////////////

/**
 * The main entry point.
 *
 * @param argc The command-line argument count.
 * @param argv The command-line argument values.
 * @return Returns 0 on success, non-zero on failure.
 */
int main( int argc, char const *argv[] ) {
  prog_name = path_basename( argv[0] );

  // Initialization MUST happen in this order.
  test_init( "INCLUDE_TIDY_TEST" );
  array_t sources = ARRAY_INIT( sizeof( tidy_source ) );
  cli_options_init( argc, argv, &sources );
  colors_init();
  cfg_init();
  sources_init();
  includes_init();
  symbols_init();

  unsigned includes_missing = 0;
  unsigned includes_unneeded = 0;

  for ( size_t i = 0; i < sources.len; ++i ) {
    tidy_source *const source = array_at_nc( &sources, i );

    char const *assoc_rel_path = NULL;
    if ( cfg_path_is_ignored( source->path, &assoc_rel_path ) )
      continue;
    if ( !source_path_add( source->path ) )
      continue;

    source->assoc_rel_path = assoc_rel_path;

    if ( IS_VERBOSE( SRC_FILE_ALWAYS ) ) {
      verbose_new_line();
      verbose_printf( "source file = \"%s\"\n", source->path );
      fflush( stdout );
    }

    if ( !opt_dry_run ) {
      char *const source_dir = path_dirname( source->path );
      ipath_set_first( source_dir );
      free( source_dir );

      source_parse( source );
      source_includes( source );
      source_implicit_proxies( source );
      source_symbols( source );

      if ( IS_VERBOSE( PROXIES_EXPLICIT ) )
        include_proxies_dump( /*want_explicit=*/true );
      // LCOV_EXCL_START: implicit proxies are platform-specific.
      if ( IS_VERBOSE( PROXIES_IMPLICIT ) )
        include_proxies_dump( /*want_explicit=*/false );
      // LCOV_EXCL_STOP

      includes_print( source );

      includes_missing += source->includes_missing;
      includes_unneeded += source->includes_unneeded;
    }

    source_cleanup( source );
  } // for

  return tidy_status( includes_missing + includes_unneeded );
}

///////////////////////////////////////////////////////////////////////////////
/* vim:set et sw=2 ts=2: */
