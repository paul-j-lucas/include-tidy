/*
**      include-tidy -- #include tidier
**      src/typedef.c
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
 * Defines structures and functions for keeping track of symbols referenced.
 */

// local
#include "pjl_config.h"
#include "typedef.h"
#include "clang_util.h"
#include "hash_table.h"
#include "include-tidy.h"
#include "options.h"
#include "util.h"
#include "verbose.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <string.h>

/// @endcond

/**
 * @addtogroup tidy-typedefs-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct statistics statistics;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Typedef statistics.
 */
struct statistics {
  double  typedef_map_max_lf;     ///< \ref typedef_map maximum load factor.
  size_t  typedef_map_max_size;   ///< \ref typedef_map maximum size.
};

////////// local variables ////////////////////////////////////////////////////

static statistics   stats;              ///< Statistics.
static hash_table_t typedef_map;        ///< Map of typedefs.

////////// local functions ////////////////////////////////////////////////////

// LCOV_EXCL_START
/**
 * Collect statistics.
 */
static void stats_collect( void ) {
  double const lf = ht_table_load_factor( &typedef_map );
  if ( lf > stats.typedef_map_max_lf )
    stats.typedef_map_max_lf = lf;
  if ( typedef_map.size > stats.typedef_map_max_lf )
    stats.typedef_map_max_size = typedef_map.size;
}
// LCOV_EXCL_STOP

// LCOV_EXCL_START
/**
 * Prints statistics if requested.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "typedef map:\n" );
  verbose_statf( vsc,
    "tm-max-load-factor = " TIDY_STAT_LF_FMT "\n", stats.typedef_map_max_lf
  );
  verbose_statf( vsc, "tm-max-ize = %zu\n", stats.typedef_map_max_size );
}
// LCOV_EXCL_STOP

/**
 * Cleans-up a tidy_typedef.
 *
 * @param tdef The tidy_typedef to clean up.  If NULL, does nothing.
 */
static void typedef_cleanup( tidy_typedef *tdef ) {
  if ( tdef != NULL )
    FREE( tdef->alias_name );
}

/**
 * Cleans-up all symbols.
 */
static void typedefs_cleanup( void ) {
  if ( IS_VERBOSE( STATISTICS ) ) {
    // LCOV_EXCL_START
    stats_collect();                    // for final source file
    verbose_print_statistics( &stats_print );
    // LCOV_EXCL_STOP
  }

  ht_table_cleanup(
    &typedef_map, POINTER_CAST( ht_free_fn_t, &typedef_cleanup )
  );
}

/**
 * Compares two tidy_typedef objects.
 *
 * @param i_tdef The first tidy_typedef.
 * @param j_tdef The second tidy_typedef.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_tdef is
 * less than, equal to, or greater than \a j_tdef, respectively.
 */
NODISCARD
static int tidy_typedef_cmp( tidy_typedef const *i_tdef,
                             tidy_typedef const *j_tdef ) {
  assert( i_tdef != NULL );
  assert( j_tdef != NULL );
  return tidy_Cursor_cmp( i_tdef->type_csr, j_tdef->type_csr );
}

/**
 * Gets the hash of \a tdef.
 *
 * @param tdef The tidy_typedef to get the hash of.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t tidy_typedef_hash( tidy_typedef const *tdef ) {
  return STATIC_CAST( ht_hash_val_t, clang_hashCursor( tdef->type_csr ) );
}

////////// extern functions ///////////////////////////////////////////////////

void typedef_add( CXCursor cursor ) {
  CXCursor const type_csr = tidy_Cursor_getCanonicalTypeDeclaration( cursor );
  if ( tidy_Cursor_isInvalid( type_csr ) )
    return;

  CXString const    alias_name_cxs = clang_getCursorSpelling( cursor );
  char const *const alias_name_cs = clang_getCString( alias_name_cxs );
  CXString const    type_name_cxs = clang_getCursorSpelling( type_csr );
  char const *const type_name_cs = clang_getCString( type_name_cxs );

  //
  // There can be declarations like:
  //
  //      using reverse_iterator = std::reverse_iterator<iterator>;
  //
  // i.e., the alias name is the same as the type name.  There's no point in
  // mapping these.
  //
  bool const is_same =
    (alias_name_cs == NULL && type_name_cs == NULL) ||
    (alias_name_cs != NULL && type_name_cs != NULL &&
     strcmp( alias_name_cs, type_name_cs ) == 0);

  clang_disposeString( alias_name_cxs );
  clang_disposeString( type_name_cxs );

  if ( is_same )
    return;

  tidy_typedef new_tdef = { .type_csr = cursor };
  ht_insert_rv_t const hti =
    ht_table_insert( &typedef_map, &new_tdef, sizeof new_tdef );
  if ( hti.inserted ) {
    tidy_typedef *const tdef = HT_DINT( hti.entry );
    tdef->alias_name = tidy_Cursor_getScopedSpelling( cursor );
  }
}

tidy_typedef const* typedef_find( CXCursor cursor ) {
  tidy_typedef const find_tdef = { .type_csr = cursor };
  ht_entry_t const *const found_ht = ht_table_find( &typedef_map, &find_tdef );
  return found_ht != NULL ? HT_DINT( found_ht ) : NULL;
}

void typedefs_init( void ) {
  RUN_ONCE {
    ht_table_init(
      &typedef_map, HT_DINT, 2.0, 769,
      POINTER_CAST( ht_cmp_fn_t, &tidy_typedef_cmp ),
      POINTER_CAST( ht_hash_fn_t, &tidy_typedef_hash )
    );
    ATEXIT( &typedefs_cleanup );
  }

  if ( IS_VERBOSE( STATISTICS ) )
    stats_collect();        // for previous source file, if any; LCOV_EXCL_LINE

  ht_table_clear(
    &typedef_map, POINTER_CAST( ht_free_fn_t, &typedef_cleanup )
  );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
