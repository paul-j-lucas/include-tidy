/*
**      include-tidy -- #include tidier
**      src/lang.c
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
**      along with this program.  If not, see <http
*/

/**
 * @file
 * Defines a data structre and function for source filename extensions and
 * languages.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "lang.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <strings.h>

/// @endcond

/**
 * @addtogroup tidy-ext-group
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

tidy_ext const* ext_find( char const *ext ) {
  assert( ext != NULL );

  static tidy_ext const EXT_MAP[] = {
    { .ext = "c",   CXLanguage_C,         false },
    { .ext = "c++", CXLanguage_CPlusPlus, false },
    { .ext = "cc",  CXLanguage_CPlusPlus, false },
    { .ext = "cp",  CXLanguage_CPlusPlus, false },
    { .ext = "cpp", CXLanguage_CPlusPlus, false },
    { .ext = "cxx", CXLanguage_CPlusPlus, false },
    { .ext = "h",   CXLanguage_C,         true  },
    { .ext = "h++", CXLanguage_CPlusPlus, true  },
    { .ext = "hh",  CXLanguage_CPlusPlus, true  },
    { .ext = "hp",  CXLanguage_CPlusPlus, true  },
    { .ext = "hpp", CXLanguage_CPlusPlus, true  },
    { .ext = "hxx", CXLanguage_CPlusPlus, true  },
  };

  FOREACH_ARRAY_ELEMENT( tidy_ext, text, EXT_MAP ) {
    if ( strcasecmp( ext, text->ext ) == 0 )
      return text;
  } // for

  return NULL;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
