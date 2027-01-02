/*
**      include-tidy -- #include tidier
**      src/proxies.c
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
 * Defines functions for implicit include proxies.
 */

// local
#include "pjl_config.h"
#include "proxies.h"
#include "cfg.h"
#include "include.h"
#include "lang.h"
#include "path_util.h"
#include "source.h"
#include "strbuf.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>                     /* for atexit(3) */
#include <string.h>

/// @endcond

/**
 * @addtogroup tidy-proxies-group
 * @{
 */

////////// local functions ////////////////////////////////////////////////////

/**
 * Given a C header \a c_name, e.g., `string.h`, gets its corresponding C++
 * header name, e.g., `cstring`, but only if the C++ header name is actually a
 * standard C++ header.
 *
 * @param c_name The C header name.
 * @param rv_path_buf A path buffer to receive the C++ header name, if any.
 * @return Returns `true` only if only if \a c_name has a filename extension of
 * `.h` and the C++ header name is actually a standard C++ header.
 */
NODISCARD
static bool get_c_cxx_header( char const *c_name, strbuf_t *rv_path_buf ) {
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

/**
 * Gets the name of the standard C++ header that \a basename is likely an
 * implementation detail of, e.g., given `vector.h` (as from libc++'s
 * `__vector/vector.h`), gets `vector`.
 *
 * @param basename The basename of the (non-standard) implementation header.
 * @param rv_path_buf A path buffer to receive the standard header name, if
 * any.
 * @return Returns `true` only if \a basename has a header extension and its
 * name without that extension is a standard header.
 */
NODISCARD
static bool get_cxx_std_header( char const *basename, strbuf_t *rv_path_buf ) {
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

/**
 * Visits each `#include` directive in a translation unit for initializing
 * implicit include proxies.
 *
 * @param cursor The cursor for the symbol in the AST being visited.
 * @param visit_par_csr The visit parent of \a cursor.
 * @param data A pointer to the tidy_source being tidied.
 * @return Always returns `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult implicit_proxies_vtor( CXCursor cursor,
                                                      CXCursor visit_par_csr,
                                                      CXClientData data ) {
  (void)visit_par_csr;
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_InclusionDirective )
    goto skip;

  CXFile const included_file = clang_getIncludedFile( cursor );
  assert( included_file != NULL );
  tidy_include *const included = include_find_by_File( included_file );
  assert( included != NULL );

  if ( included->proxy != NULL )
    goto skip;
  if ( included->depth == 0 )           // directly included: no proxy
    goto skip;
  if ( included->is_local )             // only non-local can have a proxy
    goto skip;

  tidy_include *const includer = included->includer;
  assert( includer != NULL );           // since directly included
  if ( includer->is_local )             // only non-local can be a proxy
    goto skip;

  assert( data != NULL );
  tidy_source const *const source = data;

  bool const is_included_std =
    cfg_is_standard_include( included->rel_path, source->lang );

  static strbuf_t cxx_header_buf = STRBUF_INIT();
  tidy_include *proxy = NULL;

  if ( source->lang == CXLanguage_CPlusPlus && !is_included_std ) {
    //
    // This handles a case like:
    //
    //      </usr/include/functional>
    //        </usr/include/__vector/vector.h>
    //
    // That is, a non-standard implementation header whose basename minus its
    // extension is the name of a standard header.  That standard header
    // (here, <vector>) is a better proxy than whatever standard header
    // happened to include it first, regardless of whether it was included
    // at all.
    //
    // This must precede the !is_included_std check below that would
    // otherwise make the includer the proxy.
    //
    strbuf_reset( &cxx_header_buf );
    if ( get_cxx_std_header( included->basename, &cxx_header_buf ) )
      proxy = include_find_or_add_by_rel_path( source, cxx_header_buf.str );
    if ( proxy != NULL )
      goto done;
  }

  if (// This handles a case like:
      //
      //      </usr/include/stdlib.h>
      //        </usr/include/_stdlib.h>
      //
      // That is, a standard header includes an implementation header that
      // isn't a standard header.  The standard header should be a proxy for
      // the implementation header.
      //
      !is_included_std ||

      // This handles a case like:
      //
      //      <../lib/stdlib.h>
      //        </usr/include/stdlib.h>
      //
      // That is, a local implementation of a standard header (as is done when
      // using Gnulib) eventually does a (non-standard) #include_next to
      // include the real standard one.  The local header (even though it's
      // standard) should be a proxy for the real one.
      //
      strcmp( included->basename, includer->basename ) == 0 ) {
    proxy = includer;
    goto done;
  }

  // Remaining cases are valid only for C++.
  if ( source->lang != CXLanguage_CPlusPlus )
    goto skip;

  // Remaining cases are valid only for paths that are just filenames.
  if ( !path_is_filename( included->rel_path ) )
    goto skip;

  strbuf_reset( &cxx_header_buf );
  if ( get_c_cxx_header( included->rel_path, &cxx_header_buf ) ) {
    if ( strcmp( includer->rel_path, cxx_header_buf.str ) == 0 ) {
      //
      // This handles a case like:
      //
      //      </usr/include/cstring>
      //        </usr/include/string.h>
      //
      // That is, a standard C++ header is the C++ wrapper of a C standard
      // header.
      //
      proxy = includer;
    }
    else {
      //
      // This handles a case similar to the above except check to see if the
      // standard C++ wrapper has been included at all.
      //
      proxy = include_find_by_rel_path( source, cxx_header_buf.str );
    }
  }

done:
  if ( proxy != NULL ) {
    while ( proxy->proxy != NULL )
      proxy = proxy->proxy;
    included->proxy = proxy;
  }

skip:
  return CXChildVisit_Continue;
}

////////// extern functions ///////////////////////////////////////////////////

void source_implicit_proxies( tidy_source const *source ) {
  assert( source != NULL );

  CXCursor const cursor = clang_getTranslationUnitCursor( source->tu );
  clang_visitChildren(
    cursor, &implicit_proxies_vtor, CONST_CAST( tidy_source*, source )
  );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
