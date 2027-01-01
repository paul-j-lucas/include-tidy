/*
**      PJL Library
**      src/path_util_test.c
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

// local
#include "pjl_config.h"
#include "path_util.h"
#include "strbuf.h"
#include "unit_test.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#pragma GCC diagnostic ignored "-Wunused-value"

#define STR_STRLEN(LIT)           (LIT), STRLITLEN(LIT)

/// @endcond

////////// test functions /////////////////////////////////////////////////////

static bool test_path_dirname( void ) {
  TEST_FUNC_BEGIN();

  char *path;

  // Standard multi-level paths
  TEST( strcmp( path = path_dirname( "/usr/local/bin" ), "/usr/local" ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "foo/bar/baz.txt" ), "foo/bar" ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "foo/bar" ), "foo" ) == 0 );
  free( path );

  // Paths with no directory component
  TEST( strcmp( path = path_dirname( "file.txt" ), "." ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "" ), "." ) == 0 );
  free( path );

  // Root and single-level absolute paths
  TEST( strcmp( path = path_dirname( "/" ), "/" ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "/etc" ), "/" ) == 0 );
  free( path );

  // Paths ending with a slash
  TEST( strcmp( path = path_dirname( "dir/" ), "." ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "/var/log/" ), "/var" ) == 0 );
  free( path );

  // Repeated slashes before the last component
  TEST( strcmp( path = path_dirname( "a//b" ), "a" ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "/usr///bin" ), "/usr" ) == 0 );
  free( path );
  TEST( strcmp( path = path_dirname( "//a" ), "/" ) == 0 );
  free( path );

  TEST_FUNC_END();
}

static bool test_path_ends_with( void ) {
  TEST_FUNC_BEGIN();

  TEST(  path_ends_with( STR_STRLEN( "/var/bar/x.log" ),
                         STR_STRLEN( "bar/x.log" ) ) );
  TEST( !path_ends_with( STR_STRLEN( "/var/bar/x.log" ),
                         STR_STRLEN( "foobar/x.log" ) ) );
  TEST( !path_ends_with( STR_STRLEN( "/var/bar/x.log" ),
                         STR_STRLEN( "foobarbaz/x.log" ) ) );

  TEST_FUNC_END();
}

static bool test_path_ext( void ) {
  TEST_FUNC_BEGIN();

  char const *ext;

  TEST( path_ext( "" ) == NULL );
  TEST( path_ext( "a" ) == NULL );
  TEST( path_ext( "a." ) == NULL );
  TEST( (ext = path_ext( "a.b" )) != NULL )
    && TEST( strcmp( ext, "b" ) == 0 );
  TEST( (ext = path_ext( "a.b.c" )) != NULL )
    && TEST( strcmp( ext, "c" ) == 0 );
  TEST( path_ext( "a.b/c" ) == NULL );

  TEST_FUNC_END();
}

static bool test_path_no_dot_slash( void ) {
  TEST_FUNC_BEGIN();

  TEST( strcmp( path_no_dot_slash( "a" ), "a" ) == 0 );
  TEST( strcmp( path_no_dot_slash( ".a" ), ".a" ) == 0 );
  TEST( strcmp( path_no_dot_slash( "./a" ), "a" ) == 0 );
  TEST( strcmp( path_no_dot_slash( "././a" ), "a" ) == 0 );

  TEST_FUNC_END();
}

static bool test_path_no_ext( void ) {
  TEST_FUNC_BEGIN();

  char *path;

  TEST( path_no_ext( "a" ) == NULL );
  TEST( path_no_ext( "a." ) == NULL );

  TEST( (path = path_no_ext( "a.b" )) != NULL )
    && TEST( strcmp( path, "a" ) == 0 );
  free( path );

  TEST( (path = path_no_ext( "a/b.c" )) != NULL )
    && TEST( strcmp( path, "a/b" ) == 0 );
  free( path );

  TEST( path_no_ext( "a.b/c" ) == NULL );
  TEST( path_no_ext( ".a" ) == NULL );
  TEST( path_no_ext( "a/.b" ) == NULL );

  TEST_FUNC_END();
}

static bool test_path_normalize( void ) {
  TEST_FUNC_BEGIN();

  char *path;

  // absolute paths

  TEST( (path = path_normalize( "/a" )) != NULL ) &&
    TEST( strcmp( path, "/a" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "/a/./b" )) != NULL ) &&
    TEST( strcmp( path, "/a/b" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "/a/b/." )) != NULL ) &&
    TEST( strcmp( path, "/a/b" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "/a/../b" )) != NULL ) &&
    TEST( strcmp( path, "/b" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "/a/.././b" )) != NULL ) &&
    TEST( strcmp( path, "/b" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "/a/b/../../c" )) != NULL ) &&
    TEST( strcmp( path, "/c" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "/a/b/.././../c" )) != NULL ) &&
    TEST( strcmp( path, "/c" ) == 0 );
  free( path );

  // relative paths

  char const *const cwd = path_cwd( /*len=*/NULL );
  char *const cwd_dir = path_dirname( cwd );

  TEST( (path = path_normalize( "a/../b" )) != NULL ) &&
    TEST( strcmp( path, "b" ) == 0 );
  free( path );

  if ( TEST( (path = path_normalize( "a/../../b" )) != NULL ) ) {
    strbuf_t exp_dir_buf = STRBUF_INIT();
    strbuf_puts( &exp_dir_buf, cwd_dir );
    strbuf_paths( &exp_dir_buf, "b" );
    TEST( strcmp( path, exp_dir_buf.str ) == 0 );
    strbuf_cleanup( &exp_dir_buf );
  }
  free( cwd_dir );
  free( path );

  TEST_FUNC_END();
}

static bool test_path_normalize_dot( void ) {
  TEST_FUNC_BEGIN();

  char const *const cwd = path_cwd( /*len=*/NULL );
  char       *path;

  // "dot" paths: a dot followed by zero or more slashes normalize to the CWD.
  TEST( (path = path_normalize( "." )) != NULL ) &&
    TEST( strcmp( path, cwd ) == 0 );
  free( path );

  TEST( (path = path_normalize( "./" )) != NULL ) &&
    TEST( strcmp( path, cwd ) == 0 );
  free( path );

  TEST( (path = path_normalize( ".//" )) != NULL ) &&
    TEST( strcmp( path, cwd ) == 0 );
  free( path );

  // Not "dot" paths: begin with a dot, but aren't only a dot and slashes.
  TEST( (path = path_normalize( ".a" )) != NULL ) &&
    TEST( strcmp( path, ".a" ) == 0 );
  free( path );

  TEST( (path = path_normalize( "./a" )) != NULL ) &&
    TEST( strcmp( path, "a" ) == 0 );
  free( path );

  char *const cwd_dir = path_dirname( cwd );
  TEST( (path = path_normalize( ".." )) != NULL ) &&
    TEST( strcmp( path, cwd_dir ) == 0 );
  free( path );
  free( cwd_dir );

  TEST_FUNC_END();
}

////////// main ///////////////////////////////////////////////////////////////

int main( int argc, char const *const argv[] ) {
  test_prog_init( argc, argv );

  test_path_dirname();
  test_path_ends_with();
  test_path_ext();
  test_path_no_dot_slash();
  test_path_no_ext();
  test_path_normalize();
  test_path_normalize_dot();

  return test_exit_status;
}

///////////////////////////////////////////////////////////////////////////////
/* vim:set et sw=2 ts=2: */
