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
 * Defines functions for parsing strings into languages.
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
#include <string.h>
#include <strings.h>

/// @endcond

/**
 * @addtogroup tidy-ext-lang-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct name_map name_map;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Mapping from a language name to its corresponding `CXLanguageKind`.
 */
struct name_map {
  char const           *name;           ///< Name: `"c"`, `"c++"`, or `"none"`.
  enum CXLanguageKind   lang;           ///< Language for \ref name.
};

////////// local constants ////////////////////////////////////////////////////

/**
 * Map of all common C/C++ source file extensions.
 */
static tidy_ext const EXT_MAP[] = {
  { .ext = "c",   CXLanguage_C,         false },
  { .ext = "c++", CXLanguage_CPlusPlus, false },
  { .ext = "cc",  CXLanguage_CPlusPlus, false },
  { .ext = "cp",  CXLanguage_CPlusPlus, false },
  { .ext = "cpp", CXLanguage_CPlusPlus, false },
  { .ext = "cxx", CXLanguage_CPlusPlus, false },

  { .ext = "h",   CXLanguage_C,         true },
  { .ext = "h++", CXLanguage_CPlusPlus, true },
  { .ext = "hh",  CXLanguage_CPlusPlus, true },
  { .ext = "hp",  CXLanguage_CPlusPlus, true },
  { .ext = "hpp", CXLanguage_CPlusPlus, true },
  { .ext = "hxx", CXLanguage_CPlusPlus, true },
};

/**
 * Map of language names.
 */
static name_map const NAME_MAP[] = {
  { .name = "c",    CXLanguage_C          },
  { .name = "c++",  CXLanguage_CPlusPlus  },
  { .name = "none", CXLanguage_Invalid    }
};

////////// extern functions ///////////////////////////////////////////////////

tidy_ext const* ext_find( char const *ext ) {
  assert( ext != NULL );

  FOREACH_ARRAY_ELEMENT( tidy_ext, text, EXT_MAP ) {
    if ( strcasecmp( ext, text->ext ) == 0 )
      return text;
  } // for

  return NULL;
}

bool lang_parse_name( char const *name, enum CXLanguageKind *rv_lang ) {
  assert( name != NULL );

  FOREACH_ARRAY_ELEMENT( name_map, map, NAME_MAP ) {
    if ( strcmp( name, map->name ) == 0 ) {
      if ( rv_lang != NULL )
        *rv_lang = map->lang;
      return true;
    }
  } // for

  return false;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
