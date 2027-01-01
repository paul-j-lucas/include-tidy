/*
**      include-tidy -- #include tidier
**      src/ipath.c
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
 * Defines types, global variables, and functions for `-I` paths.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "ipath.h"
#include "array.h"
#include "path_util.h"
#include "str_util.h"
#include "strbuf.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <assert.h>
#include <limits.h>                     /* PATH_MAX */
#include <stdbool.h>
#include <stdlib.h>                     /* for exit() */
#include <string.h>                     /* for str...() */
#include <sys/stat.h>
#include <unistd.h>

/// @endcond

/**
 * @addtogroup tidy-ipaths-group
 * @{
 */

////////// local variables ////////////////////////////////////////////////////

/**
 * Array of `-I` paths.
 */
static array_t ipaths = ARRAY_INIT( sizeof(tidy_ipath) );

/////////// local functions ///////////////////////////////////////////////////

static void ipath_cleanup( tidy_ipath* );

/////////// local functions ///////////////////////////////////////////////////

/**
 * Either adds or sets the first include path to \a path.
 *
 * @param path The include path to add or set.
 * @param first If `true`, sets the first path; if `false`, appends the path.
 */
static void ipath_add_impl( char const *path, bool first ) {
  assert( path != NULL );

  char path_buf[ PATH_MAX ];
  if ( realpath( path, path_buf ) == NULL )
    return;

  struct stat st;
  if ( stat( path_buf, &st ) != 0 || !S_ISDIR( st.st_mode ) )
    return;

  //
  // See if the path is a duplicate, but start looking at element 1 since 0 is
  // special in that it always holds the directory of the current source path
  // being tidied that's needed if it's in a subdirectory.
  //
  for ( size_t i = 1; i < ipaths.len; ++i ) {
    tidy_ipath const *const ipath = array_at_nc( &ipaths, i );
    if ( strcmp( path_buf, ipath->abs_path ) == 0 )
      return;
  } // for

  tidy_ipath *ipath;
  if ( first ) {
    ipath = array_front( &ipaths );
    ipath_cleanup( ipath );
  }
  else {
    ipath = array_push_back( &ipaths );
  }

  *ipath = (tidy_ipath){
    .abs_path = strdup_or_exit( path_buf ),
    .abs_path_len = strlen( path_buf )
  };
}

/**
 * Cleans-up a tidy_ipath.
 *
 * @param ipath The tidy_ipath to clean up.  If NULL, does nothing.
 */
static void ipath_cleanup( tidy_ipath *ipath ) {
  if ( ipath != NULL )
    free( ipath->abs_path );
}

/**
 * Cleans-up options.
 *
 * @sa options_init()
 */
static void ipaths_cleanup( void ) {
  array_cleanup( &ipaths, POINTER_CAST( array_free_fn_t, &ipath_cleanup ) );
}

////////// extern functions ///////////////////////////////////////////////////

void ipath_add( char const *path ) {
  ipath_add_impl( path, /*first=*/false );
}

bool ipath_find( char const *rel_path, strbuf_t *rv_abs_path_buf ) {
  assert( rel_path != NULL );
  assert( path_is_relative( rel_path ) );

  strbuf_t  abs_path_buf = STRBUF_INIT();
  bool      is_found = false;

  for ( size_t i = 0; i < ipaths.len; ++i ) {
    tidy_ipath const *const ipath = array_at_nc( &ipaths, i );
    strbuf_putsn( &abs_path_buf, ipath->abs_path, ipath->abs_path_len );
    strbuf_paths( &abs_path_buf, rel_path );
    if ( access( abs_path_buf.str, F_OK ) == 0 ) {
      is_found = true;
      break;
    }
    strbuf_reset( &abs_path_buf );
  } // for

  if ( is_found && rv_abs_path_buf != NULL )
    *rv_abs_path_buf = abs_path_buf;
  else
    strbuf_cleanup( &abs_path_buf );

  return is_found;
}

char* ipath_relativize( char const *abs_path ) {
  assert( abs_path != NULL );

  char path_buf[ PATH_MAX ];
  if ( realpath( abs_path, path_buf ) != NULL )
    abs_path = path_buf;

  size_t      longest_include_path_len = 0;
  char const *shortest_include_path = abs_path;

  for ( size_t i = 0; i < ipaths.len; ++i ) {
    tidy_ipath const *const ipath = array_at_nc( &ipaths, i );

    if ( ipath->abs_path_len > longest_include_path_len &&
         strncmp( abs_path, ipath->abs_path, ipath->abs_path_len ) == 0 ) {
      char const last_c = abs_path[ ipath->abs_path_len ];
      if ( last_c == '\0' || last_c == '/' ) {
        longest_include_path_len = ipath->abs_path_len;
        shortest_include_path = abs_path + ipath->abs_path_len;
        if ( shortest_include_path[0] == '/' )
          ++shortest_include_path;
      }
    }
  } // for

  shortest_include_path = path_no_dot_slash( shortest_include_path );
  assert( path_is_relative( shortest_include_path ) );
  return strdup_or_exit( shortest_include_path );
}

void ipath_set_first( char const *path ) {
  assert( ipaths.len > 0 );
  ipath_add_impl( path, /*first=*/true );
}

void ipaths_init( void ) {
  ASSERT_RUN_ONCE();
  ATEXIT( &ipaths_cleanup );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
