/*
**      include-tidy -- #include tidier
**      src/source.c
**
**      Copyright (C) 2026  Paul J. Lucas, et al.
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
 * Defines functions for a source file being tidied.
 */

// local
#include "pjl_config.h"
#include "source.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "include-tidy.h"
#include "print.h"
#include "str_util.h"
#include "test_util.h"
#include "util.h"

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>                     /* for exit(3) */
#include <string.h>
#include <sysexits.h>
#include <unistd.h>                     /* for access(2) */

/**
 * @addtogroup tidy-source-group
 * @{
 */

////////// local variables ////////////////////////////////////////////////////

static hash_table_t source_path_set;    ///< Source files being tidied.
static CXIndex      tidy_index;         ///< Libclang index.

////////// local functions ////////////////////////////////////////////////////

/**
 * Checks the source's translation unit for diagnostics and prints them, if
 * any.
 *
 * @note If there are errors, this function does not return.
 *
 * @param source The source file being tidied.
 */
static void source_check_diagnostics( tidy_source const *source ) {
  assert( source != NULL );
  assert( source->tu != NULL );

  unsigned const diag_count = clang_getNumDiagnostics( source->tu );
  if ( diag_count == 0 )
    return;

  unsigned error_count = 0;

  for ( unsigned i = 0; i < diag_count; ++i ) {
    CXDiagnostic const diag = clang_getDiagnostic( source->tu, i );
    enum CXDiagnosticSeverity const sev = clang_getDiagnosticSeverity( diag );
    switch ( sev ) {
      case CXDiagnostic_Error:
      case CXDiagnostic_Fatal:
        ++error_count;
        CXSourceLocation const diag_loc = clang_getDiagnosticLocation( diag );
        CXFile diag_file;
        unsigned diag_line, diag_col, diag_offset;
        clang_getSpellingLocation(
          diag_loc, &diag_file, &diag_line, &diag_col, &diag_offset
        );
        CXString const    diag_msg_cxs = clang_getDiagnosticSpelling( diag );
        char const *const diag_msg_cs = clang_getCString( diag_msg_cxs );
        CXString const    diag_path_cxs = clang_getFileName( diag_file );
        char const *const diag_path_cs = clang_getCString( diag_path_cxs );

        if ( !null_or_empty( diag_path_cs ) ) {
          print_file_error(
            diag_path_cs, diag_line, diag_col, "%s\n", diag_msg_cs
          );
          print_source_line( diag_path_cs, diag_line, diag_col, diag_offset );
        }
        else {
          print_error_from( "libclang", "%s\n", diag_msg_cs );
        }

        clang_disposeString( diag_msg_cxs );
        clang_disposeString( diag_path_cxs );
        break;
      default:
        /* suppress warning */;
    } // switch
    clang_disposeDiagnostic( diag );
  } // for

  if ( error_count > 0 ) {
    EPRINTF(
      "%s: %u error%s generated\n",
      prog_name, error_count, plural_s( error_count )
    );
    exit( EX_DATAERR );
  }
}

/**
 * Cleans-up sources.
 */
static void sources_cleanup( void ) {
  ht_table_cleanup( &source_path_set, /*free_fn=*/NULL );
  if ( tidy_index != NULL )
    clang_disposeIndex( tidy_index );
}

////////// extern functions ///////////////////////////////////////////////////

void source_cleanup( tidy_source *source ) {
  if ( source != NULL ) {
    //
    // source->assoc_rel_path points to a source_path::assoc_rel_path -- don't
    // free!
    //
    // source->path points to an argv -- don'e free!
    //
    if ( source->tu != NULL )
      clang_disposeTranslationUnit( source->tu );
  }
};

void source_parse( tidy_source *source ) {
  assert( source != NULL );
  assert( source->path != NULL );

  enum CXErrorCode const error_code = clang_parseTranslationUnit2(
    tidy_index,
    source->path,
    source->ptu_argv->elements,
    STATIC_CAST( int, source->ptu_argv->len ),
    /*unsaved_files=*/NULL,
    /*num_unsaved_files=*/0,
    CXTranslationUnit_DetailedPreprocessingRecord,
    &source->tu
  );

  switch ( error_code ) {
    // LCOV_EXCL_START
    case CXError_ASTReadError:
      print_file_error( source->path, 0, 0, "libclang AST error\n" );
      exit( EX_UNAVAILABLE );

    case CXError_Crashed:
      print_file_error( source->path, 0, 0, "libclang crashed\n" );
      exit( EX_UNAVAILABLE );

    case CXError_InvalidArguments:
      print_error( "invalid arguments given to libclang\n" );
      exit( EX_SOFTWARE );
    // LCOV_EXCL_STOP

    case CXError_Failure:
      //
      // Libclang isn't specific about the cause of a failure, so see if the
      // reason is because the source file doesn't exist or isn't readable.
      //
      // Yes, this is TOCTAU (well, TAUTOC since we're checking after the
      // fact), but it's better than nothing.
      //
      if ( access( source->path, R_OK ) == -1 ) {
        print_file_error(
          source->path, 0, 0, "%s\n", tidy_strerror( "access failed" )
        );
        exit( EX_NOINPUT );
      }
      // LCOV_EXCL_START
      print_file_error( source->path, 0, 0, "libclang failed\n" );
      exit( EX_DATAERR );
      // LCOV_EXCL_STOP

    case CXError_Success:
      //
      // All CXError_Success means is that libclang's parser didn't crash; it
      // doesn't mean the code is valid, so we have to check for diagnostics.
      //
      source_check_diagnostics( source );
      break;
  } // switch

  source->file = clang_getFile( source->tu, source->path );
}

bool source_path_add( char const *path ) {
  assert( path != NULL );
  ht_insert_rv_t const hti = ht_table_insert(
    &source_path_set, CONST_CAST( char*, path ), strlen( path ) + 1/*'\0'*/
  );
  return hti.inserted;
}

void sources_init( void ) {
  ASSERT_RUN_ONCE();

  ht_table_init(
    &source_path_set, HT_DINT, 2.0, 256,
    POINTER_CAST( ht_cmp_fn_t, &strcmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str )
  );

  tidy_index = clang_createIndex(
    /*excludeDeclarationsFromPCH=*/false,
    //
    // We only want errors printed and not warnings, so set this to false and
    // print errors ourselves.
    //
    /*displayDiagnostics=*/false
  );

  ATEXIT( &sources_cleanup );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
