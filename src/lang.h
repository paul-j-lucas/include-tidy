/*
**      include-tidy -- #include tidier
**      src/lang.h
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

#ifndef tidy_lang_h
#define tidy_lang_h

/**
 * @file
 * Declares a data structure and function for source filename extensions and
 * languages.
 */

// local
#include "pjl_config.h"                 /* must go first */

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/**
 * @defgroup tidy-lang-group Filename Extensions & Languages
 * Data structre and function for source filename extensions and languages.
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct tidy_ext tidy_ext;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Information about source file extensions.
 */
struct tidy_ext {
  char const           *ext;            ///< Extension (without the `'.'`).
  enum CXLanguageKind   lang;           ///< Language for \ref ext.
  bool                  is_header;      ///< Is this extension for a header?
};

////////// extern functions ///////////////////////////////////////////////////

/**
 * Attempts to find \a ext.
 *
 * @param ext A case-insensitive source filename extension (without the dot).
 * @return Returns the tidy_ext corresponding to \a ext if found or NULL if
 * not.
 */
NODISCARD
tidy_ext const* ext_find( char const *ext );

/**
 * Gets the language corresponding to \a ext.
 *
 * @param ext A case-insensitive source filename extension (without the dot).
 * @return Returns the language corresponding to \a ext if found or
 * `CXLanguage_Invalid` if not.
 */
NODISCARD
enum CXLanguageKind lang_from_ext( char const *ext );

/**
 * Gets the language corresponding to \a name.
 *
 * @param name The language name.  Must be one of `"c"`, `"c++"`, or `"none"`.
 * @param rv_lang Receives the language corresponding to \a name.
 * @return Returns `true` only if \a name is valid.
 */
NODISCARD
bool lang_name_parse( char const *name, enum CXLanguageKind *rv_lang );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_lang_h */
/* vim:set et sw=2 ts=2: */
