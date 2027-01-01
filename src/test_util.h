/*
**      include-tidy -- #include tidier
**      src/test_util.h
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
 * Declares functions used only when under test.
 */

// local
#include "pjl_config.h"

////////// extern functions ///////////////////////////////////////////////////

/**
 * Initializes testing.
 *
 * @param env_var The name of the environment variable containing a test format
 * string (case sensitive) to parse.
 */
void test_init( char const *env_var );

/**
 * Gets the error message corresponding to the most recent `errno` unless under
 * test.
 *
 * @remarks When under test, error messages are compared against expected
 * results.  Since error messages are operating system specific, this function
 * can return known messages when under test.
 *
 * @param msg The error message to return only if under test.
 * @return Returns \a msg if \ref opt_test `!=` #TIDY_TEST_NONE or
 * `strerror(errno)` otherwise.
 */
NODISCARD
char const* tidy_strerror( char const *msg );

///////////////////////////////////////////////////////////////////////////////
/* vim:set et sw=2 ts=2: */
