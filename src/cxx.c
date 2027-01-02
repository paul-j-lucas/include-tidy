/*
**      include-tidy -- #include tidier
**      src/cxx.c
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
 * Defines miscellanous functions for for C++.
 */

// local
#include "pjl_config.h"
#include "cxx.h"
#include "cfg.h"
#include "clang_util.h"
#include "lang.h"
#include "path_util.h"
#include "strbuf.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <assert.h>
#include <clang-c/Index.h>

// standard
#include <stdbool.h>
#include <stdlib.h>

/// @endcond

/**
 * @addtogroup tidy-cxx-group
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

CXCursor cxx_get_specialization( CXCursor vtor_par_csr, CXCursor tmpl_csr ) {
  enum CXCursorKind kind = clang_getCursorKind( tmpl_csr );
  if ( kind != CXCursor_ClassTemplate )
    return clang_getNullCursor();

  CXCursor type_csr = tidy_Cursor_getUnderlyingType( vtor_par_csr );
  if ( tidy_Cursor_isInvalid( type_csr ) )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  //
  // tidy_Cursor_getUnderlyingType() stops at typedefs, so see through them;
  // but a typedef may itself be of a pointer, reference, or array.
  //
  CXType const type = clang_getCanonicalType( clang_getCursorType( type_csr ) );
  if ( type.kind != CXType_Record )
    return clang_getNullCursor();       // LCOV_EXCL_LINE
  type_csr = clang_getTypeDeclaration( type );
  if ( tidy_Cursor_isInvalid( type_csr ) )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  //
  // For an explicit specialization or an implicit instantiation of the primary
  // template, this returns the primary template; for an implicit instantiation
  // of a partial specialization, this returns the partial specialization.
  //
  CXCursor const patt_csr = clang_getSpecializedCursorTemplate( type_csr );
  if ( tidy_Cursor_isInvalid( patt_csr ) )
    return clang_getNullCursor();       // not a specialization

  CXCursor prim_csr, spec_csr;
  kind = clang_getCursorKind( patt_csr );
  if ( kind == CXCursor_ClassTemplatePartialSpecialization ) {
    prim_csr = clang_getSpecializedCursorTemplate( patt_csr );
    spec_csr = patt_csr;
  }
  else {
    //
    // An implicit instantiation of the primary template has the location of
    // the template (either the declaration found by lookup or the definition
    // it was instantiated from) whereas an explicit specialization has its
    // own location.
    //
    CXSourceLocation const type_sloc = clang_getCursorLocation( type_csr );
    CXSourceLocation const patt_sloc = clang_getCursorLocation( patt_csr );
    if ( clang_equalLocations( type_sloc, patt_sloc ) )
      return clang_getNullCursor();     // implicit instantiation

    CXCursor const patt_def_csr = clang_getCursorDefinition( patt_csr );
    if ( !tidy_Cursor_isInvalid( patt_def_csr ) ) {
      CXSourceLocation const patt_def_sloc =
        clang_getCursorLocation( patt_def_csr );
      if ( clang_equalLocations( type_sloc, patt_def_sloc ) )
        return clang_getNullCursor();   // implicit instantiation
    }

    prim_csr = patt_csr;
    spec_csr = type_csr;
  }

  //
  // Make sure it's a specialization of the template actually referenced, not,
  // e.g., std::vector in std::vector<std::less<char const*>>.
  //
  CXCursor const canon_prim_csr = clang_getCanonicalCursor( prim_csr );
  CXCursor const canon_tmpl_csr = clang_getCanonicalCursor( tmpl_csr );
  if ( !clang_equalCursors( canon_prim_csr, canon_tmpl_csr ) )
    return clang_getNullCursor();

  CXCursor const spec_def_csr = clang_getCursorDefinition( spec_csr );
  if ( !tidy_Cursor_isInvalid( spec_def_csr ) )
    spec_csr = spec_def_csr;

  CXCursor tmpl_def_csr = clang_getCursorDefinition( tmpl_csr );
  if ( tidy_Cursor_isInvalid( tmpl_def_csr ) )
    tmpl_def_csr = tmpl_csr;

  CXFile const spec_file = tidy_getCursorLocation_File( spec_csr );
  if ( spec_file == NULL )
    return clang_getNullCursor();       // LCOV_EXCL_LINE
  CXFile const tmpl_file = tidy_getCursorLocation_File( tmpl_def_csr );
  if ( tmpl_file == NULL )
    return clang_getNullCursor();       // LCOV_EXCL_LINE
  if ( clang_File_isEqual( spec_file, tmpl_file ) )
    return clang_getNullCursor();

  return spec_csr;
}

bool get_c_cxx_header( char const *c_name, strbuf_t *rv_path_buf ) {
  assert( c_name != NULL );

  char const *const ext = path_ext( c_name );
  if ( ext == NULL )
    return false;                       // LCOV_EXCL_LINE
  tidy_ext const *const text = ext_find( ext );
  if ( text == NULL )
    return false;                       // LCOV_EXCL_LINE
  if ( text->lang != CXLanguage_C )
    return false;                       // LCOV_EXCL_LINE
  if ( !text->is_header )
    return false;                       // LCOV_EXCL_LINE

  char const *const dot = ext - 1;
  size_t const base_len = STATIC_CAST( size_t, dot - c_name );
  assert( base_len > 0 );

  strbuf_putc( rv_path_buf, 'c' );
  strbuf_putsn( rv_path_buf, c_name, base_len );
  return cfg_is_standard_include( rv_path_buf->str, CXLanguage_CPlusPlus );
}

bool get_cxx_std_header( char const *basename, strbuf_t *rv_path_buf ) {
  assert( basename != NULL );
  assert( rv_path_buf != NULL );

  char const *const ext = path_ext( basename );
  if ( ext == NULL )
    return false;
  tidy_ext const *const text = ext_find( ext );
  if ( text == NULL )
    return false;                       // LCOV_EXCL_LINE
  if ( !text->is_header )
    return false;                       // LCOV_EXCL_LINE

  char const *const dot = ext - 1;
  size_t const base_len = STATIC_CAST( size_t, dot - basename );
  assert( base_len > 0 );

  strbuf_putsn( rv_path_buf, basename, base_len );
  return cfg_is_standard_include( rv_path_buf->str, CXLanguage_CPlusPlus );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
