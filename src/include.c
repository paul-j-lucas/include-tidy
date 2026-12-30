/*
**      include-tidy -- #include tidier
**      src/include.c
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
**      along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/**
 * @file
 * Defines structures and functions for keeping track of files included.
 */

// local
#include "pjl_config.h"
#include "include.h"
#include "array.h"
#include "cfg.h"
#include "clang_util.h"
#include "color.h"
#include "hash_table.h"
#include "include-tidy.h"
#include "ipath.h"
#include "lang.h"
#include "options.h"
#include "path_util.h"
#include "print.h"
#include "proxies.h"
#include "source.h"
#include "str_util.h"
#include "strbuf.h"
#include "symbol.h"
#include "util.h"
#include "verbose.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <ctype.h>
#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
#include <stdalign.h>
#endif /* NEED_II_MATRIX */
#include <stdbool.h>
#include <stddef.h>                     /* unreachable() */
#include <stdio.h>
#include <stdlib.h>                     /* atexit() */
#include <string.h>

/// @endcond

/**
 * @addtogroup tidy-includes-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

#define INCLUDE_VERBOSE_INDENT    2     /**< Spaces per include depth. */

////////// enums //////////////////////////////////////////////////////////////

/**
 * Include files are printed in groups.
 */
enum print_group {
  PRINT_LOCAL,                          ///< Local includes (with `""`).
  PRINT_3RD_PARTY,                      ///< 3rd-party includes (with `<>`).
  PRINT_STANDARD                        ///< Standard includes (with `<>`).
};

////////// typedefs ///////////////////////////////////////////////////////////

#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
typedef unsigned short ii_matrix_t;     ///< Element type for ii_matrix.
#endif /* NEED_II_MATRIX */

typedef struct  includes_init_data        includes_init_data;
typedef struct  maybe_print_include_args  maybe_print_include_args;
typedef enum    print_group               print_group;
typedef struct  statistics                statistics;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Additional data passed to includes_init_visitor().
 */
struct includes_init_data {
  tidy_source const  *source;                   ///< Source file being tidied.
  bool                printed_includes_header;  ///< Printed "includes:" header?
};

/**
 * Additional arguments for maybe_print_include().
 */
struct maybe_print_include_args {
  tidy_source const  *source;               ///< Source file being tidied.
  bool                print_blank_line;     ///< Print a blank line?
  bool                printed_any_includes; ///< Print any includes?
  bool                printed_source_file;  ///< Printed source file name?
  print_group         want_group;           ///< Print only this include group.
};

/**
 * Include statistics.
 */
struct statistics {
  double  include_set_max_lf;     ///< \ref include_set maximum load factor.
  size_t  include_set_max_size;   ///< \ref include_set maximum size.

  /// \ref tidy_include::symbol_set maximum load factor.
  double  include_sym_set_max_lf;

  /// \ref tidy_include::symbol_set maximum size.
  size_t  include_sym_set_max_size;
};

////////// local functions ////////////////////////////////////////////////////

#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
static void         ii_matrix_visitor( CXFile, CXSourceLocation*, unsigned,
                                       CXClientData );
#endif /* NEED_II_MATRIX */

NODISCARD
static bool   include_insert( tidy_source const*, CXFile, CXFile,
                              tidy_include** ),
              is_associated_header( tidy_include const*, char const* );

NODISCARD
static char*  path_no_ext_if( char const*, char );


static void   stats_print( verbose_stat_ctx* );

NODISCARD
static int    symbol_cmp_by_name( tidy_symbol const*, tidy_symbol const* ),
              symbol_cmp_by_name_length( tidy_symbol const*,
                                         tidy_symbol const* ),
              symbol_cmp_by_ref_count( tidy_symbol const*, tidy_symbol const* ),
              symbol_merge_by_name( tidy_symbol*, tidy_symbol const* );

NODISCARD
static char*  tidy_File_getRelativePath( CXFile );

////////// local variables ////////////////////////////////////////////////////

#ifdef NEED_II_MATRIX
// All code guarded by NEED_II_MATRIX is code used for calculating an include-
// include matrix (see below).  As some point, I thought it was necessary, but,
// at least currently, it's apparently not.  But I didn't want to delete the
// code (even though it still would be in the git repo) just in case it turns
// out to be necessary after all at some point.

/**
 * Include-include matrix.
 *
 * @remarks
 * @parblock
 * <code>ii_matrix[</code>\e i<code>][</code>\e j<code>]</code> is
 * &gt; 0 only if include file \e i includes include file \e j.  The value
 * indicates the number of includes between them, i.e., 1 means \e i includes
 * \e j directly, 2 means \e i includes \e k that includes \e j, and so on.
 * Indicies are values of \ref tidy_include::instance_id "instance_id".
 *
 * The zeroth column is special in that if <code>ii_matrix[0][</code>\e
 * j<code>]</code> is &gt; 0, it means that the source path includes include
 * file \e j.
 * @endparblock
 */
static ii_matrix_t **ii_matrix;
#endif /* NEED_II_MATRIX */

static hash_table_t include_set;        ///< The set of includes files.
static statistics   stats;              ///< Statistics.

////////// local functions ////////////////////////////////////////////////////

/**
 * For the source file being tidied, gets its associated header, if any.
 *
 * @param source The source file being tidied.
 * @return Returns the associated header or NULL for none.
 */
NODISCARD
static tidy_include* get_associated_header( tidy_source const *source ) {
  assert( source != NULL );

  tidy_include *assoc_include = NULL;
  char *const   source_rel_path = ipath_relativize( source->path );
  char *const   source_path_no_ext = path_no_ext_if( source_rel_path, 'c' );

  if ( source_path_no_ext != NULL ) {
    ht_iterator_t it;
    ht_iterator_init( &it, &include_set );
    for ( tidy_include *include;
          (include = ht_iterator_next( &it )) != NULL; ) {
      if ( !include->is_local )
        continue;
      if ( source->assoc_rel_path != NULL ) {
        if ( strcmp( include->rel_path, source->assoc_rel_path ) == 0 ) {
          assoc_include = include;
          break;
        }
      }
      else if ( is_associated_header( include, source_path_no_ext ) ) {
        assoc_include = include;
        break;
      }
    } // for
    free( source_path_no_ext );
  }

  free( source_rel_path );
  return assoc_include;
}

#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
/**
 * Initializes the \ref ii_matrix.
 *
 * @param source The source file being tidied.
 * @param N The size of the matrix, i.e., <code>[</code>\e N<code>][</code>\e
 * N<code>]</code>.
 *
 * @sa [Floyd-Warshall algorithm](https://en.wikipedia.org/wiki/Floyd–Warshall_algorithm)
 */
static void ii_matrix_init( tidy_source const *source, unsigned N ) {
  ii_matrix = POINTER_CAST( ii_matrix_t**,
    matrix2d_new( sizeof(ii_matrix_t), alignof(ii_matrix_t), N, N )
  );
  for ( unsigned i = 0; i < N; ++i ) {
    for ( unsigned j = 0; j < N; ++j )
      ii_matrix[i][j] = 0;
  } // for

  clang_getInclusions( source->tu, &ii_matrix_visitor, source->file );

  for ( unsigned k = 0; k < N; ++k ) {
    for ( unsigned i = 0; i < N; ++i ) {
      if ( ii_matrix[i][k] == 0 )
        continue;
      for ( unsigned j = 0; j < N; ++j ) {
        if ( ii_matrix[k][j] == 0 )
          continue;
        ii_matrix_t const new_dist = ii_matrix[i][k] + ii_matrix[k][j];
        if ( ii_matrix[i][j] == 0 || new_dist < ii_matrix[i][j] )
          ii_matrix[i][j] = new_dist;
      } // for j
    } // for i
  } // for k
}

/**
 * Visits each file included.
 *
 * @param included_file The file being included.
 * @param inclusion_stack The source locations of includes that lead up to \a
 * included_file being included.
 * @param inclusion_len The length of \a inclusion_stack.
 * @param data The `CXFile` for a source_path.
 */
static void ii_matrix_visitor( CXFile included_file,
                               CXSourceLocation *inclusion_stack,
                               unsigned inclusion_len, CXClientData data ) {
  assert( data != NULL );

  if ( included_file == NULL || inclusion_len == 0 )
    return;
  tidy_include *const included = include_find_by_File( included_file );
  if ( included == NULL )
    return;

  CXFile const includer_file = tidy_getFileLocation_File( inclusion_stack[0] );
  if ( includer_file == NULL )
    return;

  unsigned      includer_instance_id;
  CXFile const  source_file = data;

  if ( clang_File_isEqual( includer_file, source_file ) ) {
    includer_instance_id = 0;
  }
  else {
    tidy_include *const includer = include_find_by_File( includer_file );
    if ( includer == NULL )
      return;
    includer_instance_id = includer->instance_id;
  }

  ii_matrix[ includer_instance_id ][ included->instance_id ] = 1;
}
#endif /* NEED_II_MATRIX */

/**
 * Cleans-up all memory associated with \a include but does _not_ free \a
 * include itself.
 *
 * @param include The tidy_include to clean up.  If NULL, does nothing.
 */
static void include_cleanup( tidy_include *include ) {
  if ( include != NULL ) {
    FREE( include->abs_path );
    // include->basename points to within rel_path so it doesn't need freeing
    FREE( include->rel_path );
    array_cleanup( &include->lines, /*free_fn=*/NULL );

    // Because the nodes point to existing tidy_symbol objects, use NULL.
    ht_table_cleanup( &include->symbol_set, /*free_fn=*/NULL );
  }
}

/**
 * Compares two \ref tidy_include objects by their file unique ID.
 *
 * @param i_include The first tidy_include.
 * @param j_include The second tidy_include.
 * @return Returns a number less than 0, 0, or greater than 0 if the file ID of
 * \a i_include is less than, equal to, or greater than the file ID of \a
 * j_include, respectively.
 */
NODISCARD
static int include_cmp_by_fuid( tidy_include const *i_include,
                                tidy_include const *j_include ) {
  assert( i_include != NULL );
  assert( j_include != NULL );
  return tidy_FileUniqueID_cmp( &i_include->fuid, &j_include->fuid );
}

/**
 * Compares two \ref tidy_include objects by their relative paths for printing.
 *
 * @param i_pp A pointer to the the first tidy_include pointer.
 * @param j_pp A pointer to the second tidy_include pointer.
 * @return Returns a number less than 0, 0, or greater than 0 if the relative
 * path of \a *i_pp is less than, equal to, or greater than the relative path
 * of \a *j_pp, respectively.
 */
NODISCARD
static int include_cmp_for_print( void const *i_pp, void const *j_pp ) {
  assert( i_pp != NULL );
  assert( j_pp != NULL );

  tidy_include const *const i_include =
    *POINTER_CAST( tidy_include const**, i_pp );
  tidy_include const *const j_include =
    *POINTER_CAST( tidy_include const**, j_pp );

  int const cmp = CMP_3WAY( i_include->sort_rank, j_include->sort_rank );
  return cmp != 0 ? cmp : strcmp( i_include->rel_path, j_include->rel_path );
}

/**
 * Attempts to find a tidy_include by \a rel_path.
 *
 * @param source The source file being tidied.
 * @param rel_path The relative path of the tidy_include to find.
 * @param allow_insert If `true` and no tidy_include is found having \a
 * rel_path, a new tidy_include is created.
 * @return Returns the tidy_include corresponding to \a rel_path if found or
 * NULL if not found.
 */
NODISCARD
static tidy_include* include_find_by_rel_path_impl( tidy_source const *source,
                                                    char const *rel_path,
                                                    bool allow_insert ) {
  assert( source != NULL );
  assert( rel_path != NULL );
  assert( path_is_relative( rel_path ) );

  strbuf_t      abs_path_buf = STRBUF_INIT();
  tidy_include *include = NULL;

  if ( ipath_find( rel_path, &abs_path_buf ) ) {
    CXFile const include_file = clang_getFile( source->tu, abs_path_buf.str );
    if ( include_file != NULL ) {
      if ( allow_insert ) {
        if ( include_insert( source, include_file, NULL, &include ) ) {
          //
          // The fact that a tidy_include having rel_path was inserted means
          // the user didn't #include it to declare a particular symbol ---
          // which explains why it wasn't found and so inserted.
          //
          // We need to set its depth to non-zero since it doesn't appear in
          // the file being tidied.
          //
          include->depth = 1;
        }
      }
      else {
        tidy_include find_include = {
          .fuid = tidy_getFileUniqueID( include_file )
        };
        ht_entry_t const *const entry =
          ht_table_find( &include_set, &find_include );
        include = entry != NULL ? HT_DINT( entry ) : NULL;
      }
    }
  }

  strbuf_cleanup( &abs_path_buf );
  return include;
}

/**
 * Helper function for include_get_proxy() that gets the proxy for \a include.
 *
 * @param include The include file to get the proxy for.
 * @return Returns the proxy for \a include or NULL if it has no proxy.
 */
static tidy_include* include_get_proxy_impl( tidy_include *include ) {
  assert( include != NULL );

  if ( !include->is_proxy_valid ) {
    char const *const proxy_rel_path =
      cfg_header_get_proxy( include->rel_path );
    if ( proxy_rel_path != NULL ) {
      include->proxy =
        include_find_by_rel_path( include->source, proxy_rel_path );
      if ( include->proxy != NULL )
        include->is_proxy_explicit = true;
    }
    include->is_proxy_valid = true;
  }

  return include->proxy;
}

/**
 * Calculates the hash of \a include.
 *
 * @param include The tidy_include to calculate the hash of.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t include_hash( tidy_include const *include ) {
  return STATIC_CAST( ht_hash_val_t, tidy_FileUniqueID_hash( &include->fuid ) );
}

/**
 * Either inserts a new tidy_include for \a included_file or returns the
 * existing one.
 *
 * @param source The source being tidied.
 * @param included_file The include's file.
 * @param includer_file The include file including \a include_file, if any.
 * @param pinclude A pointer to receive the new or existing tidy_include.
 * @return Returns `true` only if a new tidy_include was inserted.
 */
static bool include_insert( tidy_source const *source, CXFile included_file,
                            CXFile includer_file, tidy_include **pinclude ) {
  assert( source != NULL );
  assert( pinclude != NULL );

  tidy_include new_include = {
    .fuid = tidy_getFileUniqueID( included_file )
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &include_set, &new_include, sizeof new_include );
  tidy_include *const include = HT_DINT( hti.entry );

  if ( hti.inserted ) {
    CXString const abs_path_cxs = tidy_File_getRealPathName( included_file );
    include->abs_path = tidy_dupCString( abs_path_cxs );
    include->file     = included_file;
    include->fuid     = tidy_getFileUniqueID( included_file );
    include->is_local = path_is_local( include->abs_path );
    include->source   = source;

    //
    // We don't call ipath_relativize( included->abs_path ) because that would
    // relativize the real path with symlinks, if any, resolved.  That might be
    // surprising to the user if the linked-to file has a different name.
    //
    // For example, on macOS, Readline is just a wrapper around Editline and has
    // this:
    //
    //      /usr/include/readline/
    //        readline.h -> ../editline/readline.h
    //
    // If the user includes it unnecessarily, it would print:
    //
    //      #include <editline/readline.h>  // DELETE LINE xx
    //
    // that the user didn't include with that name.  Therefore, relativize the
    // original CXFile's path.
    //
    include->rel_path = tidy_File_getRelativePath( included_file );

    include->basename = path_basename( include->rel_path );
#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
    include->instance_id = include_set.size;
#endif /* NEED_II_MATRIX */
    array_init( &include->lines, sizeof(unsigned) );
    ht_table_init(
      // Use HT_DPTR to make nodes point to existing tidy_symbol objects in
      // symbol_set in symbol.c.
      &include->symbol_set, HT_DPTR, 2.0, 64,
      POINTER_CAST( ht_cmp_fn_t, &symbol_cmp_by_key ),
      POINTER_CAST( ht_hash_fn_t, &symbol_hash )
    );

    if ( includer_file != NULL ) {
      include->includer = include_find_by_File( includer_file );
      assert( include->includer != NULL );
      include->depth = include->includer->depth + 1;
    }

    cfg_include_set_attr( include );
  }

  *pinclude = include;
  return hti.inserted;
}

/**
 * Cleans-up set of included files.
 */
static void includes_cleanup( void ) {
  if ( IS_VERBOSE( STATISTICS ) )
    verbose_print_statistics( &stats_print ); // LCOV_EXCL_LINE

#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
  free( ii_matrix );
#endif /* NEED_II_MATRIX */
  ht_table_cleanup(
    &include_set, POINTER_CAST( ht_free_fn_t, &include_cleanup )
  );
}

/**
 * Visits each `#include` directive in a translation unit to initialize \ref
 * include_set.

 * @remarks
 * @parblock
 * This `CXCursorVisitor` for `clang_visitChildren()` is used rather than a
 * `CXInclusionVisitor` for `clang_getInclusions()` because the latter reports
 * only headers that Clang actually entered.  Once a header having either an
 * include guard has been entered, Clang's multiple-include optimization skips
 * every subsequent `#include`, so `clang_getInclusions()` never reports those.
 * In contrast, `clang_visitChildren()` will visit _every_ `#include`.  This is
 * necessary to:
 *
 *  + Detect duplicate direct `#include`s.
 *
 *  + Handle a header that's initially included indirectly but later included
 *    directly.
 *
 *  + Not consider a symbolic or hard link to an already included file to be a
 *    duplicate.
 *
 * @endparblock
 *
 * @param cursor The cursor for the symbol in the AST being visited.
 * @param visit_par_csr The visit parent of \a cursor.
 * @param data A pointer to a includes_init_data.
 * @return Always returns `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult includes_init_visitor( CXCursor cursor,
                                                      CXCursor visit_par_csr,
                                                      CXClientData data ) {
  (void)visit_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_InclusionDirective )
    goto skip;

  assert( data != NULL );
  includes_init_data *const iid = data;

  unsigned          include_line, include_col;
  CXSourceLocation  includer_sloc = clang_getCursorLocation( cursor );
  CXFile const      included_file = clang_getIncludedFile( cursor );
  CXFile            includer_file;
  bool const        is_direct = clang_Location_isFromMainFile( includer_sloc );

  clang_getSpellingLocation(
    includer_sloc, &includer_file, &include_line, &include_col,
    /*offset=*/NULL
  );

  tidy_include *included;
  bool const inserted = include_insert(
    iid->source, included_file, is_direct ? NULL : includer_file, &included
  );
  if ( !inserted ) {
    if ( is_direct ) {
      //
      // This handles a case like:
      //
      //      "util.h"
      //        </usr/include/stdlib.h>
      //      ...
      //      </usr/include/stdlib.h>
      //
      // That is, a header was initially included indirectly, but then later
      // included directly.
      //
      included->depth = 0;
      included->includer = NULL;
    }
    else {
      tidy_include *const old_includer = included->includer;
      if ( old_includer != NULL ) {
        //
        // This handles a case like:
        //
        //      </usr/include/sys/wait.h>
        //        </usr/include/sys/signal.h> // #define SIGSTOP 17
        //      ...
        //      </usr/include/signal.h>
        //        </usr/include/sys/signal.h>
        //
        // That is, a standard header (e.g., sys/wait.h) includes a non-
        // standard header (e.g., sys/signal.h) so sys/signal.h's includer is
        // set to sys/wait.h.
        //
        // Later, the standard header version of the non-standard header (e.g.,
        // signal.h) is included that also includes the non-standard header
        // (sys/signal.h), so sys/signal.h's includer should be reset to be
        // signal.h because, later still, sys/signal's proxy will then be set
        // to be signal.h, not sys/wait.h, so signal.h will be considered the
        // header that defines SIGSTOP (which is correct) instead of sys/wait.h
        // (which is incorrect).
        //
        tidy_include *const includer = include_find_by_File( includer_file );
        if ( includer != old_includer &&
            strcmp( included->basename, includer->basename ) == 0 ) {
          included->includer = includer;
        }
      }
      goto done;
    }
  }

  if ( IS_VERBOSE( INCLUDES_ALL ) ||
      (IS_VERBOSE( INCLUDES_DIRECT ) && included->depth == 0) ) {
    if ( verbose_new_section( &iid->printed_includes_header ) ) {
      verbose_printf(
        "%s includes:\n", IS_VERBOSE( INCLUDES_ALL ) ? "all" : "direct"
      );
    }

    char const *const delims = include_get_delims( included );
    char const *const included_path = opt_test != TIDY_TEST_NONE ?
      included->rel_path : included->abs_path;

    if ( IS_VERBOSE( INCLUDES_ALL ) ) {
      // LCOV_EXCL_START: includes are platform-specific.
      verbose_printf(
        "  %2u%*s %c%s%c\n",
        included->depth,
        STATIC_CAST( int, included->depth * INCLUDE_VERBOSE_INDENT ), "",
        delims[0], included_path, delims[1]
      );
      // LCOV_EXCL_STOP
    }
    else {
      verbose_printf( "  %c%s%c\n", delims[0], included_path, delims[1] );
    }
  }

done:
  if ( !is_direct )
    goto skip;

  //
  // The file was directly included, so we need to add the line number on which
  // it was included to an array of such lines.  If the array ends up having
  // more than one line in it, then all but the first are duplicate includes.
  //
  // Note: in libclang, it's OK to compare CXFile pointers directly.
  //
  if ( !inserted && included_file != included->file ) {
    //
    // However, if the file wasn't inserted (because it's a duplicate by file
    // ID), but its original name is NOT the same, it means it was either a
    // symbolic or hard link to a file that was already included.  This should
    // NOT be considered a duplicate.
    //
    // For example, when using GNU Readline with history, one typically does:
    //
    //      #include <readline/readline.h>
    //      #include <readline/history.h>
    //
    // However, on macOS, Readline is just a wrapper around Editline and has
    // this:
    //
    //      /usr/include/readline/
    //        history.h -> ../editline/readline.h
    //        readline.h -> ../editline/readline.h
    //
    // Because they're symlink'd to the same file, they'll (of course) have the
    // same unique file ID, so one will be considered a duplicate of the other.
    // But the user used Readline correctly by including both readline.h and
    // history.h, so the user's code should NOT have one considered a duplicate
    // of the other.
    //
    goto skip;
  }

  *(unsigned*)array_push_back( &included->lines ) = include_line;

skip:
  return CXChildVisit_Continue;
}

/**
 * Gets whether \a include is the associated header for the file currently
 * being tidied.
 *
 * @param include The include to check.
 * @param source_file_no_ext A source path but without its filename extension.
 * @return Returns `true` only if \a include is the associated header for the
 * file currently being tidied.
 */
NODISCARD
static bool is_associated_header( tidy_include const *include,
                                  char const *source_file_no_ext ) {
  assert( include != NULL );
  assert( source_file_no_ext != NULL );

  char *const include_path_no_ext = path_no_ext_if( include->rel_path, 'h' );
  bool is_match = false;

  if ( include_path_no_ext != NULL ) {
    //
    // If this include file's name matches the source file's (without
    // extension), it's the .h associated with the .c, so sort this include
    // file first, e.g.:
    //
    //      // foo.c
    //      #include "foo.h"              // associated header sorted first
    //      #include "a.h"
    //      #include "b.h"
    //
    is_match = strcmp( include_path_no_ext, source_file_no_ext ) == 0;
  }

  free( include_path_no_ext );
  return is_match;
}

/**
 * For \a include, makes a comment containing a comma-separated list of the
 * symbols used.
 *
 * @param source The source file being tidied.
 * @param include The tidy_include to make the comment for.
 * @return Returns said comment.
 *
 * @note The caller is responsible for freeing the returned string.
 */
NODISCARD
static char* make_symbols_comment( tidy_source const *source,
                                   tidy_include const *include ) {
  assert( source != NULL );
  assert( include != NULL );

  array_t symbol_array = ARRAY_INIT( sizeof(tidy_symbol) );
  array_reserve( &symbol_array, include->symbol_set.size );

  ht_iterator_t it;
  ht_iterator_init( &it, &include->symbol_set );
  for ( tidy_symbol const *sym; (sym = ht_iterator_next( &it )) != NULL; )
    *(tidy_symbol*)array_push_back( &symbol_array ) = *sym;

  if ( source->lang == CXLanguage_CPlusPlus ) {
    //
    // Since C++ allows function, operator, and template overloading, there can
    // be multiple entries with the same name, so sort then merge duplicates'
    // reference counts.
    //
    array_qsort(
      &symbol_array,
      POINTER_CAST( array_cmp_fn_t, &symbol_cmp_by_name )
    );
    array_merge(
      &symbol_array,
      POINTER_CAST( array_merge_fn_t, &symbol_merge_by_name ),
      /*free_fn=*/NULL
    );
  }

  if ( opt_comment_symbols == TIDY_COMMENT_SYM_MOST_REF ) {
    //
    // We could sort by ref_count as in the TIDY_COMMENT_SYM_REF_COUNT case
    // below, then use only the last element, but sorting is O(n log n),
    // whereas just iterating through the entire array is O(n).
    //
    tidy_symbol const *most_ref_sym = array_front_nc( &symbol_array );
    for ( size_t i = 1; i < symbol_array.len; ++i ) {
      tidy_symbol const *const sym = array_at_nc( &symbol_array, i );
      if ( sym->ref_count > most_ref_sym->ref_count )
        most_ref_sym = sym;
    } // for
    return strdup_or_exit( most_ref_sym->name );
  }

  switch ( opt_comment_symbols ) {
    case TIDY_COMMENT_SYM_ALPHA:
      if ( source->lang != CXLanguage_CPlusPlus ) {
        array_qsort(
          &symbol_array,
          POINTER_CAST( array_cmp_fn_t, &symbol_cmp_by_name )
        );
      }
      break;
    case TIDY_COMMENT_SYM_LENGTH:
      array_qsort(
        &symbol_array,
        POINTER_CAST( array_cmp_fn_t, &symbol_cmp_by_name_length )
      );
      break;
    case TIDY_COMMENT_SYM_MOST_REF:
      unreachable();
    case TIDY_COMMENT_SYM_REF_COUNT:
      array_qsort(
        &symbol_array,
        POINTER_CAST( array_cmp_fn_t, &symbol_cmp_by_ref_count )
      );
      break;
  } // switch

  bool          comma = false;
  size_t const  fixed_len = opt_align_column +
                  strlen( opt_comment_style[0] ) +
                  strlen( opt_comment_style[1] );
  bool          is_done = false;
  strbuf_t      symbols_buf = STRBUF_INIT();

  for ( size_t i = 0; !is_done && i < symbol_array.len; ++i ) {
    tidy_symbol const *const sym =
      (tidy_symbol const*)array_at_nc( &symbol_array, i );
    char const   *sym_name = sym->name;
    size_t const  sym_name_len = strlen( sym_name );
    size_t        add_len = (comma ? STRLITLEN( ", " ) : 0) + sym_name_len;
    size_t        new_line_len = fixed_len + symbols_buf.len + add_len;

    if ( symbols_buf.len > 0 && new_line_len > opt_line_length ) {
      // The next symbol doesn't fit: try adding ", ..." instead.
      add_len = STRLITLEN( ", ..." );
      new_line_len = fixed_len + symbols_buf.len + add_len;
      if ( new_line_len > opt_line_length )
        break;                          // ", ..." didn't fit either
      sym_name = "...";
      is_done = true;
    }

    strbuf_sepsn_puts(
      &symbols_buf, ", ", STRLITLEN( ", " ), &comma, sym_name
    );
  } // for

  array_cleanup( &symbol_array, /*free_fn=*/NULL );
  return strbuf_take( &symbols_buf );
}

/**
 * Possibly print an include directive.
 *
 * @param include The tidy_include to print (possibly).
 * @param args The maybe_print_include_args to use.
 */
static void maybe_print_include( tidy_include const *include,
                                 maybe_print_include_args *args ) {
  assert( include != NULL );
  assert( args != NULL );

  bool const keep = include->handling == TIDY_HANDLE_KEEP;

  if ( keep && !opt_all_includes )
    return;

  print_group group;
  if ( include->is_local )
    group = PRINT_LOCAL;
  else if ( cfg_is_standard_include( include->rel_path, args->source->lang ) )
    group = PRINT_STANDARD;
  else
    group = PRINT_3RD_PARTY;
  if ( group != args->want_group )
    return;

  if ( IS_VERBOSE( SRC_FILE_VIOLATIONS ) &&
       false_set( &args->printed_source_file ) ) {
    verbose_printf( "%s\n", args->source->path );
  }

  char       *comment = NULL;
  bool        do_print_include = false;
  bool const  is_direct = include->depth == 0;
  bool        reset_opt_comment_style = false;
  char const *sgr_color = NULL;

  if ( include->is_needed || keep ) {
    if ( is_direct || keep ) {
      do_print_include = opt_all_includes;
    }
    else {
      sgr_color = sgr_include_add;
      do_print_include = true;
    }
    if ( do_print_include && opt_comment_style[0][0] != '\0' )
      comment = make_symbols_comment( args->source, include );
  }
  else if ( is_direct ) {
    if ( opt_comment_style[0][0] == '\0' ) {
      opt_comment_style[0] = "// ";
      reset_opt_comment_style = true;
    }
    unsigned const line = *(unsigned*)array_front_nc( &include->lines );
    asprintf_or_exit( &comment, "DELETE LINE %u", line );
    sgr_color = sgr_include_del;
    do_print_include = true;
  }

  char const *const delims = include_get_delims( include );
  if ( do_print_include ) {
    if ( true_clear( &args->print_blank_line ) )
      putchar( '\n' );
    print_include( sgr_color, delims, include->rel_path, comment );
    args->printed_any_includes = true;
  }

  if ( include->lines.len > 1 ) {
    if ( opt_comment_style[0][0] == '\0' ) {
      opt_comment_style[0] = "// ";
      reset_opt_comment_style = true;
    }
    if ( true_clear( &args->print_blank_line ) )
      putchar( '\n' );

    unsigned const first_line = *(unsigned*)array_front_nc( &include->lines );
    for ( unsigned i = 1; i < include->lines.len; ++i ) {
      free( comment );
      unsigned const line = *(unsigned*)array_at_nc( &include->lines, i );
      if ( include->is_needed ) {
        asprintf_or_exit( &comment,
          "DELETE LINE %u (same as line %u)", line, first_line
        );
      }
      else {
        asprintf_or_exit( &comment, "DELETE LINE %u", line );
      }
      print_include( sgr_include_del, delims, include->rel_path, comment );
    } // for

    args->printed_any_includes = true;
  }

  free( comment );
  if ( reset_opt_comment_style )
    opt_comment_style[0] = "";
}

/**
 * Gets the pathname of \a path without its filename extension, but only if the
 * first character of its extension is \a if_ext_0.
 *
 * @param path The path.
 * @param if_ext_0 The character that the first character of the filename
 * extension of \a path must match ignoring case.
 * @return Returns \a path without its extension, but only if the first
 * character of its extension matches \a if_ext_0 ignoring case; NULL
 * otherwise.
 */
NODISCARD
static char* path_no_ext_if( char const *path, char if_ext_0 ) {
  assert( path != NULL );

  char const *const ext = path_ext( path );
  if ( ext == NULL || tolower( ext[0] ) != if_ext_0 )
    return NULL;
  tidy_ext const *const text = ext_find( ext );
  return text != NULL ? path_no_ext( path ) : NULL;
}

/**
 * Gets whether \a include should be printed.
 *
 * @param include The tidy_include to check.
 * @return Returns `true` only if \a include should be printed.
 */
NODISCARD
static bool should_print_include( tidy_include const *include ) {
  assert( include != NULL );

  if ( include->lines.len > 1 )
    return true;

  if ( include->is_needed && include->handling == TIDY_HANDLE_ELIDE )
    return false;

  if ( opt_all_includes &&
       (include->is_needed || include->handling == TIDY_HANDLE_KEEP) ) {
    return true;
  }

  bool const is_direct = include->depth == 0;
  if ( include->is_needed != is_direct )
    return true;

  return false;
}

// LCOV_EXCL_START
/**
 * Collect statistics.
 */
static void stats_collect( void ) {
  double lf = ht_table_load_factor( &include_set );
  if ( lf > stats.include_set_max_lf )
    stats.include_set_max_lf = lf;
  if ( include_set.size > stats.include_set_max_lf )
    stats.include_set_max_size = include_set.size;

  size_t max_size = 0;
  double max_lf = -1.0;

  // Find the include file having the symbol set with the largest load factor.
  ht_iterator_t it;
  ht_iterator_init( &it, &include_set );
  for ( tidy_include const *include;
        (include = ht_iterator_next( &it )) != NULL; ) {
    lf = ht_table_load_factor( &include->symbol_set );
    if ( lf > max_lf )
      max_lf = lf;
    size_t const size = include->symbol_set.size;
    if ( size > max_size )
      max_size = size;
  } // for

  if ( max_lf > stats.include_sym_set_max_lf )
    stats.include_sym_set_max_lf = max_lf;

  if ( max_size > stats.include_sym_set_max_size )
    stats.include_sym_set_max_size = max_size;
}
// LCOV_EXCL_STOP

// LCOV_EXCL_START
/**
 * Prints statistics.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "include set:\n" );
  verbose_statf( vsc,
    "is-max-load-factor = " TIDY_STAT_LF_FMT "\n",
    stats.include_set_max_lf
  );
  verbose_statf( vsc, "is-max-size = %zu\n", stats.include_set_max_size );

  verbose_statf( vsc,
    "is-ss-max-load-factor = " TIDY_STAT_LF_FMT "\n",
    stats.include_sym_set_max_lf
  );
  verbose_statf( vsc,
    "is-ss-max-size = %zu\n",
    stats.include_sym_set_max_size
  );
}
// LCOV_EXCL_STOP

/**
 * Compares two \ref tidy_symbol objects by their name length.
 *
 * @param i_sym The first symbol.
 * @param j_sym The second symbol.
 * @return Returns a number less than 0, 0, or greater than 0 if the length of
 * the first symbol's name is less than, equal to, or greater than the length
 * of the second symbol's name, respectively.
 *
 * @sa symbol_cmp_by_name_length()
 * @sa symbol_cmp_by_ref_count()
 */
NODISCARD
static int symbol_cmp_by_name( tidy_symbol const *i_sym,
                               tidy_symbol const *j_sym ) {
  assert( i_sym != NULL );
  assert( j_sym != NULL );

  return strcmp( i_sym->name, j_sym->name );
}

/**
 * Compares two \ref tidy_symbol objects by their name length.
 *
 * @param i_sym The first symbol.
 * @param j_sym The second symbol.
 * @return Returns a number less than 0, 0, or greater than 0 if the length of
 * the first symbol's name is less than, equal to, or greater than the length
 * of the second symbol's name, respectively.
 *
 * @sa symbol_cmp_by_name()
 * @sa symbol_cmp_by_ref_count()
 */
NODISCARD
static int symbol_cmp_by_name_length( tidy_symbol const *i_sym,
                                      tidy_symbol const *j_sym ) {
  assert( i_sym != NULL );
  assert( j_sym != NULL );

  size_t const i_len = strlen( i_sym->name );
  size_t const j_len = strlen( j_sym->name );

  int const cmp = CMP_3WAY( i_len, j_len );
  return cmp != 0 ? cmp : strcmp( i_sym->name, j_sym->name );
}

/**
 * Compares two \ref tidy_symbol objects by their \ref tidy_symbol::ref_count
 * "reference count", descending.
 *
 * @param i_sym The first symbol.
 * @param j_sym The second symbol.
 * @return Returns a number less than 0, 0, or greater than 0 if the reference
 * count of the second symbol is less than, equal to, or greater than the
 * reference count of the first symbol, respectively.
 *
 * @sa symbol_cmp_by_name()
 * @sa symbol_cmp_by_name_length()
 */
NODISCARD
static int symbol_cmp_by_ref_count( tidy_symbol const *i_sym,
                                    tidy_symbol const *j_sym ) {
  assert( i_sym != NULL );
  assert( j_sym != NULL );

  // Descending, so j_sym is first.
  int const cmp = CMP_3WAY( j_sym->ref_count, i_sym->ref_count );
  return cmp != 0 ? cmp : strcmp( i_sym->name, j_sym->name );
}

/**
 * Compares two \ref tidy_symbol objects by \ref tidy_symbol::name "name" and
 * possibly merges their \ref tidy_symbol::ref_count "reference counts".
 *
 * @param unique_sym The symbol to compare and possibly merge the \a
 * maybe_dup_sym's \ref tidy_symbol::ref_count "ref_count" to.
 * @param maybe_dup_sym The symbol to compare against and possible merge its
 * \ref tidy_symbol::ref_count "ref_count" from.
 * @return Returns zero only if the symbols' names are equal; non-zero
 * otherwise.
 */
NODISCARD
static int symbol_merge_by_name( tidy_symbol *unique_sym,
                                 tidy_symbol const *maybe_dup_sym ) {
  int const cmp = symbol_cmp_by_name( unique_sym, maybe_dup_sym );
  if ( cmp == 0 )
    unique_sym->ref_count += maybe_dup_sym->ref_count;
  return cmp;
}

/**
 * Given a file having either an absolute or relative path, gets its normalized
 * relative path.
 *
 * @param file The file to get the relative path for.
 * @return Returns the normalized, relative path of \a file.
 *
 * @note The caller is responsible for freeing the returned string.
 */
NODISCARD
static char* tidy_File_getRelativePath( CXFile file ) {
  assert( file != NULL );

  CXString const  path_cxs = clang_getFileName( file );
  char *const     path = path_normalize( clang_getCString( path_cxs ) );

  clang_disposeString( path_cxs );

  // The string handling here is overly complicated:
  //
  //  + At this point, path is a string we're responsible for.
  //
  //  + ipath_relativize() returns a pointer within path.
  //
  //  + But at clean-up time, we would have to free the original path.
  //
  //  + Therefore, strdup the relativized path (the portion within path) and
  //    free the original path now.

  char *const rel_path = strdup_or_exit( ipath_relativize( path ) );
  free( path );
  return rel_path;
}

////////// extern functions ///////////////////////////////////////////////////

tidy_include const* include_add_symbol( CXFile include_file,
                                        tidy_symbol const *sym ) {
  assert( include_file != NULL );
  assert( sym != NULL );

  tidy_include *include = include_find_by_File( include_file );
  if ( include != NULL ) {
    include = include_get_proxy( include );
    include->is_needed = true;
    ht_table_insert( &include->symbol_set, CONST_CAST( tidy_symbol*, sym ), 0 );
  }
  return include;
}

tidy_include* include_find_by_File( CXFile file ) {
  assert( file != NULL );

  tidy_include find_include = { .fuid = tidy_getFileUniqueID( file ) };
  ht_entry_t const *const entry =
    ht_table_find( &include_set, &find_include );
  return entry != NULL ? HT_DINT( entry ) : NULL;
}

tidy_include* include_find_by_rel_path( tidy_source const *source,
                                        char const *rel_path ) {
  return include_find_by_rel_path_impl(
    source, rel_path, /*allow_insert=*/false
  );
}

tidy_include* include_find_or_add_by_rel_path( tidy_source const *source,
                                               char const *rel_path ) {
  return include_find_by_rel_path_impl(
    source, rel_path, /*allow_insert=*/true
  );
}

tidy_include* include_get_proxy( tidy_include *include ) {
  assert( include != NULL );

  // This code is equivalent to the "main phase" given for Brent's algorithm
  // here <https://en.wikipedia.org/wiki/Cycle_detection#Brent's_algorithm>.
  // The other two phases of the code there aren't needed here.

  tidy_include *tortoise = include;
  tidy_include *hare = include;
  unsigned power = 1;
  unsigned steps = 0;                   // "lam" on Wikipedia

  for ( tidy_include *proxy;
        (proxy = include_get_proxy_impl( hare )) != NULL; ) {
    hare = proxy;
    if ( hare == tortoise ) {
      print_file_warning( hare->rel_path, 0, 0, "proxy cycle detected\n" );
      return include;
    }
    if ( ++steps == power ) {
      tortoise = hare;
      power <<= 1;
      steps = 0;
    }
  } // for

  return hare;
}

void include_proxies_dump( bool want_explicit ) {
  ht_iterator_t it;
  ht_iterator_init( &it, &include_set );
  bool printed_proxies_header = false;

  for ( tidy_include const *include;
        (include = ht_iterator_next( &it )) != NULL; ) {
    if ( include->proxy == NULL )
      continue;
    if ( include->is_proxy_explicit != want_explicit )
      continue;                         // LCOV_EXCL_LINE
    if ( verbose_new_section( &printed_proxies_header ) ) {
      verbose_printf(
        "%s proxies:\n",
        want_explicit ? "explicit" : "implicit"
      );
    }
    char const *const delims = include_get_delims( include );
    char const *const proxy_delims = include_get_delims( include->proxy );

    char const *include_path, *proxy_path;
    if ( opt_test != TIDY_TEST_NONE ) {
      include_path = include->rel_path;
      proxy_path = include->proxy->rel_path;
    }
    else {
      // LCOV_EXCL_START: coverage is run when opt_test != TIDY_TEST_NONE.
      include_path = include->abs_path;
      proxy_path = include->proxy->abs_path;
      // LCOV_EXCL_STOP
    }

    verbose_printf(
      "  %c%s%c -> %c%s%c\n",
      delims[0], include_path, delims[1],
      proxy_delims[0], proxy_path, proxy_delims[1]
    );
  } // for
}

void includes_init( void ) {
  ASSERT_RUN_ONCE();
  ht_table_init(
    &include_set, HT_DINT, 2.0, 1024,
    POINTER_CAST( ht_cmp_fn_t, &include_cmp_by_fuid ),
    POINTER_CAST( ht_hash_fn_t, &include_hash )
  );
  ATEXIT( &includes_cleanup );
}

void includes_print( tidy_source *source ) {
  assert( source != NULL );

  array_t include_array = ARRAY_INIT( sizeof(tidy_include*) );
  array_reserve( &include_array, include_set.size );

  tidy_include *const assoc_include = get_associated_header( source );
  if ( assoc_include != NULL ) {
    assoc_include->is_needed = true;
    assoc_include->sort_rank = TIDY_SORT_ASSOCIATED;
  }

  ht_iterator_t it;
  ht_iterator_init( &it, &include_set );
  for ( tidy_include const *include;
        (include = ht_iterator_next( &it )) != NULL; ) {
    if ( should_print_include( include ) ) {
      *(tidy_include const**)array_push_back( &include_array ) = include;
      if ( include->handling != TIDY_HANDLE_KEEP ) {
        if ( !include->is_needed )
          ++source->includes_unneeded;
        else if ( include->depth > 0 )
          ++source->includes_missing;
      }
      if ( include->lines.len > 1 ) {
        source->includes_unneeded +=
          STATIC_CAST( unsigned, include->lines.len ) - 1;
      }
    }
  } // for

  array_qsort( &include_array, &include_cmp_for_print );

  // Print local includes.
  maybe_print_include_args args = { .source = source };
  for ( size_t i = 0; i < include_array.len; ++i ) {
    tidy_include const *const include =
      *(tidy_include const**)array_at_nc( &include_array, i );
    maybe_print_include( include, &args );
  } // for

  // Print non-local, non-standard includes.
  if ( opt_all_includes && true_clear( &args.printed_any_includes ) )
    args.print_blank_line = true;
  args.want_group = PRINT_3RD_PARTY;
  for ( size_t i = 0; i < include_array.len; ++i ) {
    tidy_include const *const include =
      *(tidy_include const**)array_at_nc( &include_array, i );
    maybe_print_include( include, &args );
  } // for

  // Print standard includes.
  if ( opt_all_includes && true_clear( &args.printed_any_includes ) )
    args.print_blank_line = true;
  args.want_group = PRINT_STANDARD;
  for ( size_t i = 0; i < include_array.len; ++i ) {
    tidy_include const *const include =
      *(tidy_include const**)array_at_nc( &include_array, i );
    maybe_print_include( include, &args );
  } // for

  array_cleanup( &include_array, /*free_fn=*/NULL );
}

void source_includes( tidy_source const *source ) {
  assert( source != NULL );

  ht_table_clear(
    &include_set, POINTER_CAST( ht_free_fn_t, &include_cleanup )
  );

  CXCursor cursor = clang_getTranslationUnitCursor( source->tu );
  includes_init_data iid = { .source = source };
  clang_visitChildren( cursor, &includes_init_visitor, &iid );

#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
  ii_matrix_init( source, include_set.size + 1 );
#endif /* NEED_II_MATRIX */

  if ( IS_VERBOSE( STATISTICS ) )
    stats_collect();                    // LCOV_EXCL_LINE

  source_implicit_proxies( source );
}

#ifdef NEED_II_MATRIX                   /* See comment above ii_matrix def. */
unsigned tidy_File_includes( CXFile ref_file, CXFile def_file ) {
  tidy_include const *const def_include = include_find_by_File( def_file );
  if ( def_include == NULL )
    return 0;

  unsigned ref_id;

  if ( ref_file != NULL ) {
    tidy_include const *const ref_include = include_find_by_File( ref_file );
    if ( ref_include == NULL )
      return 0;
    ref_id = ref_include->instance_id;
  }
  else {
    ref_id = 0;
  }

  return ii_matrix[ ref_id ][ def_include->instance_id ];
}
#endif /* NEED_II_MATRIX */

///////////////////////////////////////////////////////////////////////////////

/// @cond DOXYGEN_IGNORE

extern inline char const* include_get_delims( tidy_include const* );

/// @endcond

/** @} */

/* vim:set et sw=2 ts=2: */
