/*
**      include-tidy -- #include tidier
**      src/test_util.c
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

/**
 * @file
 * Defines functions used only when under test.
 */

// local
#include "pjl_config.h"
#include "options.h"
#include "str_util.h"
#include "util.h"

// system
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sysexits.h>

////////// extern functions ///////////////////////////////////////////////////

void test_init( char const *env_var ) {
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

char const* tidy_strerror( char const *msg ) {
  return opt_test != TIDY_TEST_NONE ? msg : strerror( errno );
}

///////////////////////////////////////////////////////////////////////////////
/* vim:set et sw=2 ts=2: */
