/*
**      include-tidy -- #include tidier
**      src/cxx.h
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

#ifndef tidy_cxx_h
#define tidy_cxx_h

/**
 * @file
 * Declares miscellaneous functions for C++.
 */

// local
#include "pjl_config.h"
#include "strbuf.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/// @endcond

/**
 * @defgroup tidy-cxx-group C++ Miscellaneous Functions.
 * Miscellaneous functions for C++.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Gets the cursor of the user-declared (explicit or partial) specialization of
 * the C++ class template \a tmpl_csr that a `TemplateRef` actually resolves
 * to, but only if that specialization is declared in a different header than
 * the primary template.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      // less.hpp
 *      #include <functional>
 *      namespace std {
 *        template<> struct less<char const*> { ... };
 *      }
 *
 *      // test.cpp
 *      #include "less.hpp"
 *      std::less<char const*> const comparator;
 *
 * the `TemplateRef` for `less` references the primary template declared in
 * (an implementation header of) `<functional>`, but the class actually used
 * is the explicit specialization declared in `less.hpp`, hence `less.hpp` is
 * the header that's needed.
 * @endparblock
 *
 * @param vtor_par_csr The visit parent cursor of the `TemplateRef`.
 * @param tmpl_csr The cursor of the class template the `TemplateRef`
 * references.
 * @return Returns said cursor (its definition, if any) or the null cursor if
 * either the type isn't a specialization of \a tmpl_csr, it's an implicit
 * instantiation of the primary template, or the specialization is declared in
 * the same file as the primary template.
 */
NODISCARD
CXCursor cxx_get_specialization( CXCursor vtor_par_csr, CXCursor tmpl_csr );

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
bool get_c_cxx_header( char const *c_name, strbuf_t *rv_path_buf );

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
bool get_cxx_std_header( char const *basename, strbuf_t *rv_path_buf );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_cxx_h */
/* vim:set et sw=2 ts=2: */
