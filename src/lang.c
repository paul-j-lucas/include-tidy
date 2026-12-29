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
 * Defines a data structure and function for source filename extensions and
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
 * @addtogroup tidy-lang-group
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

tidy_ext const* ext_find( char const *ext ) {
  assert( ext != NULL );

  static tidy_ext const EXT_MAP[] = {
    { "c",   CXLanguage_C,         false },
    { "c++", CXLanguage_CPlusPlus, false },
    { "cc",  CXLanguage_CPlusPlus, false },
    { "cp",  CXLanguage_CPlusPlus, false },
    { "cpp", CXLanguage_CPlusPlus, false },
    { "cxx", CXLanguage_CPlusPlus, false },
    { "h",   CXLanguage_C,         true  },
    { "h++", CXLanguage_CPlusPlus, true  },
    { "hh",  CXLanguage_CPlusPlus, true  },
    { "hp",  CXLanguage_CPlusPlus, true  },
    { "hpp", CXLanguage_CPlusPlus, true  },
    { "hxx", CXLanguage_CPlusPlus, true  },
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
