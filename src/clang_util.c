/*
**      include-tidy -- #include tidier
**      src/clang_util.c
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
 * Defines utility functions for libclang.
 */

// local
#include "pjl_config.h"
#include "clang_util.h"
#include "fnv1a.h"
#include "path_util.h"
#include "str_util.h"
#include "strbuf.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/// @endcond

/**
 * @addtogroup clang-util-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

#ifdef HAVE_TYPEOF
typedef typeof( ((CXFileUniqueID*)0)->data[0] ) CXFileUniqueID_data_t;
#else
typedef unsigned long long CXFileUniqueID_data_t;
#endif /* HAVE_TYPEOF */

typedef struct getCursorByName_data getCursorByName_data;
typedef CXString                  (*getCursorName_fn)( CXCursor );
typedef CXCursor                  (*getCursorParent_fn)( CXCursor );
typedef struct isBaseClass_data     isBaseClass_data;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Additional data passed to getCursorByName_visitor().
 */
struct getCursorByName_data {
  char const *find_name;                ///< The name to find.
  CXCursor    found_csr;                ///< The name's cursor, if found.
  CXCursor    skip_csr;                 ///< Skip this cursor.
  bool        cxx_recurse_into_scope;   ///< C++: recurse into scope?
};

/**
 * Additional data passed to isBaseClass_visitor().
 */
struct isBaseClass_data {
  /**
   * A candidate base class.
   *
   * @note This _must_ be set to a canonical cursor.
   */
  CXCursor base_csr;

  /**
   * Set to `true` only if \ref base_csr is a base class of a given cursor.
   */
  bool is_base;
};

////////// local functions ////////////////////////////////////////////////////

NODISCARD
static bool tidy_Cursor_isScopeDecl( CXCursor );

////////// local functions ////////////////////////////////////////////////////

/**
 * A helper function for tidy_getCursorByName() that visits each symbol within
 * a scope attempting to find one having \ref getCursorByName_data::find_name
 * "find_name".
 *
 * @param cursor The cursor being visited.
 * @param vis_par_csr The visit parent of \a cursor.
 * @param data The getCursorByName_data to use.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Recurse`.
 */
static enum CXChildVisitResult getCursorByName_visitor( CXCursor cursor,
                                                        CXCursor vis_par_csr,
                                                        CXClientData data ) {
  (void)vis_par_csr;
  assert( data != NULL );

  getCursorByName_data *const gcbnd = data;

  if ( clang_equalCursors( cursor, gcbnd->skip_csr ) )
    goto skip;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );

  if ( clang_isDeclaration( kind ) || kind == CXCursor_MacroDefinition ) {
    CXString const    name_cxs = clang_getCursorSpelling( cursor );
    char const *const name_cs = clang_getCString( name_cxs );
    bool const        is_found = strcmp( name_cs, gcbnd->find_name ) == 0;

    clang_disposeString( name_cxs );

    if ( is_found ) {
      gcbnd->found_csr = cursor;
      return CXChildVisit_Break;
    }
  }

  switch ( kind ) {
    case CXCursor_CXXBaseSpecifier:;
      CXCursor base_csr = clang_getCursorReferenced( cursor );
      if ( tidy_Cursor_isInvalid( base_csr ) ) {
        // LCOV_EXCL_START
        CXType const type = clang_getCursorType( cursor );
        base_csr = clang_getTypeDeclaration( type );
        // LCOV_EXCL_STOP
      }
      if ( !tidy_Cursor_isInvalid( base_csr ) )
        clang_visitChildren( base_csr, &getCursorByName_visitor, data );
      break;

    case CXCursor_Namespace:
      if ( gcbnd->cxx_recurse_into_scope )
        return CXChildVisit_Recurse;
      break;

    default:
      /* suppress warning */;
  } // switch

skip:
  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getFirstChild() that visits only the first
 * child cursor, if any, of a cursor.
 *
 * @param cursor The cursor being visited.
 * @param vis_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive the first child cursor.
 * @return Always returns `CXChildVisit_Break`.
 *
 * @sa getFirstExprChild_visitor()
 */
static enum CXChildVisitResult getFirstChild_visitor( CXCursor cursor,
                                                      CXCursor vis_par_csr,
                                                      CXClientData data ) {
  (void)vis_par_csr;
  assert( data != NULL );

  CXCursor *const first_csr = data;
  *first_csr = cursor;
  return CXChildVisit_Break;
}

/**
 * A helper function for tidy_Cursor_getFirstExprChild() that visits only the
 * first expression child cursor, if any, of a cursor.
 *
 * @param cursor The cursor being visited.
 * @param vis_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive the first expression child cursor.
 * @return Returns `CXChildVisit_Break` if \a cursor is an expression or
 * `CXChildVisit_Continue` otherwise.
 *
 * @sa getFirstChild_visitor()
 */
static enum CXChildVisitResult getFirstExprChild_visitor( CXCursor cursor,
                                                          CXCursor vis_par_csr,
                                                          CXClientData data ) {
  (void)vis_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( clang_isExpression( kind ) ) {
    assert( data != NULL );
    CXCursor *const expr_csr = data;
    *expr_csr = cursor;
    return CXChildVisit_Break;
  }
  return CXChildVisit_Continue;
}

/**
 * Given a cursor at a local name of an enumeration, class, class data member,
 * class member function, structure, union, or namespace, gets the fully scoped
 * name skipping inline namespaces.
 *
 * @param cursor The cursor at a symbol.
 * @param name_fn The libclang function to use to get the name of \a cursor.
 * @param sbuf The strbuf to use.
 */
static void getScopedName_impl( CXCursor cursor, getCursorName_fn name_fn,
                                strbuf_t *sbuf ) {
  assert( name_fn != NULL );
  assert( sbuf != NULL );

  CXCursor vis_par_csr = cursor;
  do {
    vis_par_csr = clang_getCursorSemanticParent( vis_par_csr );
  } while ( clang_Cursor_isInlineNamespace( vis_par_csr ) );

  if ( tidy_Cursor_isScopeDecl( vis_par_csr ) )
    getScopedName_impl( vis_par_csr, name_fn, sbuf );

  CXString const name_cxs = (*name_fn)( cursor );
  char const *const name = null_if_empty( clang_getCString( name_cxs ) );
  if ( name == NULL || name[0] == '(' )
    goto done;  // Skip "(anonymous ...)" and "(unnamed ...)".

  if ( sbuf->len > 0 )
    strbuf_putsn( sbuf, "::", STRLITLEN( "::" ) );
  strbuf_puts( sbuf, name );

done:
  clang_disposeString( name_cxs );
}

/**
 * Helper function for both tidy_Cursor_getScopedDisplayName() and
 * tidy_Cursor_getScopedSpelling().
 *
 * @param cursor The cursor at a symbol.
 * @param name_fn The libclang function to use to get the name of \a cursor.
 * @return Returns the fully scoped name.
 *
 * @note The caller is responsible for freeing the returned string.
 */
static char* getScopedName_thunk( CXCursor cursor, getCursorName_fn name_fn ) {
  assert( name_fn != NULL );

  CXCursor const ref_csr = clang_getCursorReferenced( cursor );
  if ( !tidy_Cursor_isInvalid( ref_csr ) )
    cursor = ref_csr;

  strbuf_t sbuf = STRBUF_INIT();
  getScopedName_impl( cursor, name_fn, &sbuf );
  return strbuf_take( &sbuf );
}

/**
 * Helper function for tidy_Cursor_getTypeRef() that visits the children of \a
 * cursor looking for a TypeRef to a class.
 *
 * @param cursor The cursor being visited.
 * @param vis_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive the type cursor.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Recurse`.
 */
static enum CXChildVisitResult getTypeRef_visitor( CXCursor cursor,
                                                   CXCursor vis_par_csr,
                                                   CXClientData data ) {
  (void)vis_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_TemplateRef:
    case CXCursor_TypeRef:;
      CXCursor const ref_csr = clang_getCursorReferenced( cursor );
      if ( tidy_Cursor_isClassDecl( ref_csr ) ) {
        assert( data != NULL );
        CXCursor *const type_ref_csr = data;
        *type_ref_csr = ref_csr;
        return CXChildVisit_Break;
      }
      break;
    default:
      /* suppress warning */;
  } // switch

  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_isInheritedFrom() that visits the children
 * of a class looking for a base class.
 *
 * @param cursor The cursor being visited.
 * @param vis_par_csr The visit parent of \a cursor.
 * @param data The isBaseClass_data to use.
 * @return Returns `CXChildVisit_Break` only if a base class is found;
 * otherwise returns `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult isBaseClass_visitor( CXCursor cursor,
                                                    CXCursor vis_par_csr,
                                                    CXClientData data ) {
  (void)vis_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind == CXCursor_CXXBaseSpecifier ) {
    CXCursor ref_csr = clang_getCursorReferenced( cursor );
    if ( tidy_Cursor_isInvalid( ref_csr ) ) {
      // LCOV_EXCL_START
      CXType const type = clang_getCursorType( cursor );
      ref_csr = clang_getTypeDeclaration( type );
      // LCOV_EXCL_STOP
    }
    ref_csr = clang_getCanonicalCursor( ref_csr );

    assert( data != NULL );
    isBaseClass_data *const ibcd = data;

    if ( clang_equalCursors( ref_csr, ibcd->base_csr ) ||
         tidy_Cursor_isInheritedFrom( ref_csr, ibcd->base_csr ) ||
         tidy_Cursor_isTemplateSpecializationOf( ibcd->base_csr, ref_csr ) ) {
      ibcd->is_base = true;
      return CXChildVisit_Break;
    }
  }

  return CXChildVisit_Continue;
}

/**
 * Helper function for tidy_Cursor_isOrInClassTemplate() that gets whether \a
 * cursor is, or is nested within, a class template, or a specialization of
 * one.
 *
 * @param cursor The cursor to check.
 * @param parent_fn The libclang function to use to get the parent of \a
 * cursor.
 * @return Returns `true` only if \a cursor is, or is nested within, a class
 * template.
 */
NODISCARD
static bool isOrInClassTemplate_impl( CXCursor cursor,
                                      getCursorParent_fn parent_fn ) {
  assert( parent_fn != NULL );

  for ( cursor = (*parent_fn)( cursor ); !tidy_Cursor_isInvalid( cursor );
        cursor = (*parent_fn)( cursor ) ) {
    enum CXCursorKind const kind = clang_getCursorKind( cursor );
    switch ( kind ) {
      case CXCursor_ClassDecl:
      case CXCursor_StructDecl:
      case CXCursor_UnionDecl:;
        CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( cursor );
        if ( !tidy_Cursor_isInvalid( tmpl_csr ) )
          return true;
        break;

      case CXCursor_ClassTemplate:
      case CXCursor_ClassTemplatePartialSpecialization:
        return true;

      case CXCursor_TranslationUnit:
        return false;

      default:
        /* suppress warning */;
    } // switch
  } // for

  return false;
}

/**
 * Gets the first expression child cursor of \a cursor, if any.
 *
 * @param cursor The cursor to get the first expression child cursor of, if
 * any.
 * @return Returns the first child expression cursor of \a cursor, or the null
 * cursor if none.
 *
 * @sa tidy_Cursor_getFirstChild()
 */
static CXCursor tidy_Cursor_getFirstExprChild( CXCursor cursor ) {
  CXCursor expr_child_csr = clang_getNullCursor();
  clang_visitChildren( cursor, &getFirstExprChild_visitor, &expr_child_csr );
  return expr_child_csr;
}

/**
 * Gets the TypeRef child cursor of \a cursor, if any.
 *
 * @param cursor The cursor to get the TypeRef child cursor of.
 * @return Returns the TypeRef child cursor of \a cursor or the null cursor if
 * none.
 */
NODISCARD
static CXCursor tidy_Cursor_getTypeRef( CXCursor cursor ) {
  CXCursor type_csr = clang_getNullCursor();
  clang_visitChildren( cursor, &getTypeRef_visitor, &type_csr );
  return type_csr;
}

/**
 * Gets the root initializer for a variable.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      int a = 42;
 *      int b = a;
 *
 * If passed the cursor for the DeclRefExpr for `b`, will return `42`.
 * @endparblock
 *
 * @param expr_csr The cursor for the initializing expression.
 * @return Returns the root initializer expression or \a expr_csr (without
 * UnexposedExpr) if no other initializer expressions exist.
 *
 * @sa tidy_Cursor_getVarInitNoUnaryOps()
 */
NODISCARD
static CXCursor tidy_Cursor_getVarInit( CXCursor expr_csr ) {
  expr_csr = tidy_Cursor_skipUnexposedDown( expr_csr );
  enum CXCursorKind kind = clang_getCursorKind( expr_csr );
  if ( kind == CXCursor_DeclRefExpr ) {
    CXCursor const ref_csr = clang_getCursorReferenced( expr_csr );
    kind = clang_getCursorKind( ref_csr );
    if ( kind == CXCursor_VarDecl ) {
      CXCursor const init_csr = tidy_Cursor_getFirstExprChild( ref_csr );
      if ( !clang_Cursor_isNull( init_csr ) )
        return tidy_Cursor_getVarInit( init_csr );
    }
  }
  return expr_csr;
}

/**
 * Gets whether the kind of \a cursor can be inherited from a base class into a
 * derived class.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is inheritable.
 */
NODISCARD
static bool tidy_Cursor_isInheritable( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    // data members
    case CXCursor_FieldDecl:
    case CXCursor_VarDecl:              // static data members
    // member functions
    case CXCursor_CXXMethod:
    case CXCursor_ConversionFunction:
    case CXCursor_FunctionTemplate:
    // types
    case CXCursor_TypeAliasDecl:
    case CXCursor_TypedefDecl:
      return true;
    default:
      return false;
  } // switch
}

/**
 * Gets whether \a cursor is, or is nested within, a class template, or a
 * specialization of one.
 *
 * @remarks Such cursors can't be matched via `clang_getCursorUSR()` since an
 * instantiation's USR is different from its declaration's.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is, or is nested within, a class
 * template.
 */
NODISCARD
static bool tidy_Cursor_isOrInClassTemplate( CXCursor cursor ) {
  return  isOrInClassTemplate_impl( cursor, &clang_getCursorSemanticParent ) ||
          isOrInClassTemplate_impl( cursor, &clang_getCursorLexicalParent  );
}

/**
 * Gets whether \a cursor is a class, class template, enumeration, namespace,
 * structure, or union declaration.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is a class, class template,
 * enumeration, namespace, structure, or union.
 *
 * @sa tidy_Cursor_isClassDecl()
 */
NODISCARD
static bool tidy_Cursor_isScopeDecl( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_ClassDecl:
    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_EnumDecl:
    case CXCursor_Namespace:
    case CXCursor_StructDecl:
    case CXCursor_TypeAliasDecl:
    case CXCursor_TypedefDecl:
    case CXCursor_UnionDecl:
      return true;
    default:
      return false;
  } // switch
}

/**
 * Gets the cursor for the identifier given by \a token within \a scope_csr,
 * but only if \a token actually is an identifier.
 *
 * @param tu The translation unit to use.
 * @param token The token to get the cursor for.
 * @param scope_csr The cursor of the scope to search within.
 * @return Returns said cursor; or an invalid cursor if \a token is an
 * identifier, but not found; or the null cursor if \a token is not an
 * identifier.
 *
 * @sa tidy_getCursorByName()
 */
NODISCARD
static CXCursor tidy_getCursorByNameToken( CXTranslationUnit tu, CXToken token,
                                           CXCursor scope_csr ) {
  CXTokenKind const token_kind = clang_getTokenKind( token );
  if ( token_kind != CXToken_Identifier )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  CXString const    token_cxs = clang_getTokenSpelling( tu, token );
  char const *const token_cs = clang_getCString( token_cxs );
  CXCursor const    rv_csr = tidy_getCursorByName( token_cs, scope_csr );

  clang_disposeString( token_cxs );
  return rv_csr;
}

////////// extern functions ///////////////////////////////////////////////////

int tidy_Cursor_cmp( CXCursor i_csr, CXCursor j_csr ) {
  int cmp = CMP_3WAY( i_csr.kind, j_csr.kind );
  if ( cmp != 0 )
    return cmp;

  cmp = CMP_3WAY( i_csr.xdata, j_csr.xdata );
  if ( cmp != 0 )
    return cmp;                         // LCOV_EXCL_LINE

  // See <https://github.com/llvm/llvm-project/blob/4f5675a0500f9ccc60dcbabb57e1c4dc88c40a84/clang/tools/libclang/CIndex.cpp#L6706>.
  if ( clang_isDeclaration( i_csr.kind ) )
    i_csr.data[1] = j_csr.data[1] = NULL;

  for ( unsigned i = 0; i < ARRAY_SIZE( ((CXCursor*)0)->data ); ++i ) {
    uintptr_t const i_uint = STATIC_CAST( uintptr_t, i_csr.data[i] );
    uintptr_t const j_uint = STATIC_CAST( uintptr_t, j_csr.data[i] );
    cmp = CMP_3WAY( i_uint, j_uint );
    if ( cmp != 0 )
      return cmp;
  } // for

  return 0;
}

CXCursor tidy_Cursor_getClassAsWritten( CXCursor cursor ) {
  cursor = tidy_Cursor_skipUnexposedDown( cursor );
  CXCursor const ref_csr = clang_getCursorReferenced( cursor );
  if ( !clang_Cursor_isNull( ref_csr ) ) {
    CXCursor const type_csr = tidy_Cursor_getTypeRef( ref_csr );
    if ( !clang_Cursor_isNull( type_csr ) )
      return type_csr;
  }
  return tidy_Cursor_getUnderlyingType( cursor );
}

CXCursor tidy_Cursor_getFirstChild( CXCursor cursor ) {
  CXCursor child_csr = clang_getNullCursor();
  clang_visitChildren( cursor, &getFirstChild_visitor, &child_csr );
  return child_csr;
}

CXCursor tidy_Cursor_getFirstExposedChild( CXCursor cursor ) {
  return tidy_Cursor_skipUnexposedDown( tidy_Cursor_getFirstChild( cursor ) );
}

CXCursor tidy_Cursor_getOutermostClass( CXCursor cursor ) {
  CXCursor enclosing_csr = clang_getNullCursor();

  while ( !clang_Cursor_isNull( cursor ) ) {
    if ( tidy_Cursor_isClassDecl( cursor ) )
      enclosing_csr = cursor;
    else if ( !clang_Cursor_isNull( enclosing_csr ) )
      break;
    cursor = clang_getCursorSemanticParent( cursor );
  } // wnile

  return enclosing_csr;
}

char* tidy_Cursor_getScopedDisplayName( CXCursor cursor ) {
  return getScopedName_thunk( cursor, &clang_getCursorDisplayName );
}

char* tidy_Cursor_getScopedSpelling( CXCursor cursor ) {
  return getScopedName_thunk( cursor, &clang_getCursorSpelling );
}

CXCursor tidy_Cursor_getUnderlyingType( CXCursor cursor ) {
  CXType type = clang_getCursorType( cursor );
  for ( bool done = false; !done; ) {
    switch ( type.kind ) {
      case CXType_ConstantArray:
      case CXType_DependentSizedArray:
      case CXType_IncompleteArray:
      case CXType_VariableArray:
        type = clang_getArrayElementType( type );
        break;
      case CXType_Pointer:
        type = clang_getPointeeType( type );
        break;
      case CXType_LValueReference:
      case CXType_RValueReference:
        type = clang_getNonReferenceType( type );
        break;
      default:
        done = true;
        break;
    } // switch
  } // for

  return clang_getTypeDeclaration( type );
}

CXCursor tidy_Cursor_getVarInitNoUnaryOps( CXCursor expr_csr ) {
  while ( !tidy_Cursor_isInvalid( expr_csr ) ) {
    CXCursor const init_csr = tidy_Cursor_getVarInit( expr_csr );
    enum CXCursorKind const kind = clang_getCursorKind( init_csr );
    switch ( kind ) {
      case CXCursor_ParenExpr:
      case CXCursor_UnaryOperator:
        expr_csr = tidy_Cursor_getFirstExposedChild( init_csr );
        if ( !tidy_Cursor_isInvalid( expr_csr ) &&
             !clang_equalCursors( expr_csr, init_csr ) ) {
          continue;
        }
        FALLTHROUGH;
      default:
        return init_csr;
    } // switch
  } // while

  return expr_csr;                      // LCOV_EXCL_LINE
}

bool tidy_Cursor_isBeforeInTranslationUnit( CXCursor i_csr, CXCursor j_csr ) {
  if ( tidy_Cursor_isInvalid( i_csr ) || tidy_Cursor_isInvalid( j_csr ) )
    return false;
  CXSourceLocation const i_sloc = clang_getCursorLocation( i_csr );
  CXSourceLocation const j_sloc = clang_getCursorLocation( j_csr );
  return clang_isBeforeInTranslationUnit( i_sloc, j_sloc );
}

bool tidy_Cursor_isClassDecl( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_ClassDecl:
    case CXCursor_StructDecl:
    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_UnionDecl:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_isFunctionDecl( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_FunctionDecl:
    case CXCursor_FunctionTemplate:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_isInFile( CXCursor cursor, CXFile file ) {
  assert( file != NULL );

  CXFile const cursor_file = tidy_getCursorLocation_File( cursor );
  return cursor_file != NULL && clang_File_isEqual( cursor_file, file );
}

bool tidy_Cursor_isInheritedFrom( CXCursor cursor, CXCursor base_csr ) {
  if ( tidy_Cursor_isInvalid( cursor ) || tidy_Cursor_isInvalid( base_csr ) )
    return false;

  if ( tidy_Cursor_isInheritable( base_csr ) )
    base_csr = clang_getCursorSemanticParent( base_csr );
  if ( !tidy_Cursor_isClassDecl( base_csr ) )
    return false;
  base_csr = clang_getCanonicalCursor( base_csr );

  while ( !tidy_Cursor_isInvalid( cursor ) ) {
    enum CXCursorKind const kind = clang_getCursorKind( cursor );
    if ( clang_isTranslationUnit( kind ) )
      break;

    if ( tidy_Cursor_isClassDecl( cursor ) ) {
      if ( tidy_Cursor_isTemplateSpecializationOf( base_csr, cursor ) )
        return true;
      isBaseClass_data ibcd = { .base_csr = base_csr };
      clang_visitChildren( cursor, &isBaseClass_visitor, &ibcd );
      if ( ibcd.is_base )
        return true;
    }

    CXCursor par_csr = clang_getCursorSemanticParent( cursor );
    if ( unlikely( tidy_Cursor_isInvalid( par_csr ) ||
                   clang_equalCursors( par_csr, cursor ) ) ) {
      // LCOV_EXCL_START
      par_csr = clang_getCursorLexicalParent( cursor );
      // LCOV_EXCL_STOP
    }
    cursor = par_csr;
  } // while

  return false;
}

#ifdef NEED_tidy_Cursor_isInheritedMemberFunctionCall
// See comment above tidy_Cursor_isInheritedMemberFunctionCall() declaration.

bool tidy_Cursor_isInheritedMemberFunctionCall( CXCursor expr_csr,
                                                CXCursor *rv_cls_csr ) {
  expr_csr = tidy_Cursor_getVarInit( expr_csr );
  expr_csr = tidy_Cursor_skipUnexposedDown( expr_csr );

  enum CXCursorKind kind = clang_getCursorKind( expr_csr );
  if ( kind != CXCursor_CallExpr )
    return false;                       // LCOV_EXCL_LINE

  // Get the class of the member function.
  CXCursor const callee_csr = tidy_Cursor_getFirstExposedChild( expr_csr );
  kind = clang_getCursorKind( callee_csr );
  if ( kind != CXCursor_MemberRefExpr )
    return false;                       // LCOV_EXCL_LINE
  CXCursor const mbr_fn_csr = clang_getCursorReferenced( callee_csr );
  if ( clang_Cursor_isNull( mbr_fn_csr ) )
    return false;                       // LCOV_EXCL_LINE
  CXCursor mbr_fn_cls_csr = clang_getCursorSemanticParent( mbr_fn_csr );
  mbr_fn_cls_csr = clang_getCanonicalCursor( mbr_fn_cls_csr );
  if ( clang_Cursor_isNull( mbr_fn_cls_csr ) )
    return false;                       // LCOV_EXCL_LINE

  // Get the object the member function is being called on.
  CXCursor const obj_csr = tidy_Cursor_getFirstExposedChild( callee_csr );
  if ( clang_Cursor_isNull( obj_csr ) )
    return false;                       // LCOV_EXCL_LINE
  CXCursor obj_cls_csr = tidy_Cursor_getUnderlyingType( obj_csr );
  obj_cls_csr = clang_getCanonicalCursor( obj_cls_csr );
  if ( clang_Cursor_isNull( obj_cls_csr ) )
    return false;                       // LCOV_EXCL_LINE

  // Is the object's class inherited from the member function's class?
  if ( !tidy_Cursor_isInheritedFrom( obj_cls_csr, mbr_fn_cls_csr ) )
    return false;

  if ( rv_cls_csr != NULL )
    *rv_cls_csr = mbr_fn_cls_csr;
  return true;
}
#endif /* NEED_tidy_Cursor_isInheritedMemberFunctionCall */

bool tidy_Cursor_isOutOfLineDefinition( CXCursor cursor, CXCursor vis_par_csr,
                                        CXCursor *rv_cls_csr ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_VarDecl:
      if ( clang_isCursorDefinition( cursor ) ) {
        CXCursor const cls_csr = clang_getCursorSemanticParent( cursor );
        bool const is_out_of_line = !clang_equalCursors( vis_par_csr, cls_csr );
        if ( is_out_of_line && rv_cls_csr != NULL )
          *rv_cls_csr = cls_csr;
        return is_out_of_line;
      }
      break;
    default:
      /* suppress warning */;
  } // switch
  return false;
}

bool tidy_Cursor_isReservedName( CXCursor cursor, enum CXLanguageKind lang ) {
  bool              is_reserved = false;
  CXString const    name_cxs = clang_getCursorSpelling( cursor );
  char const *const name = clang_getCString( name_cxs );

  if ( null_or_empty( name ) )
    goto done;                          // LCOV_EXCL_LINE

  if ( name[0] == '_' ) {
    if ( name[1] == '_' || isupper( STATIC_CAST( unsigned char, name[1] ) ) ) {
      is_reserved = true;
    }
    else {
      switch ( lang ) {
        case CXLanguage_C:;
          enum CXLinkageKind const linkage = clang_getCursorLinkage( cursor );
          if ( linkage == CXLinkage_External )
            is_reserved = true;
          break;
        case CXLanguage_CPlusPlus:;
          CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
          enum CXCursorKind const sem_par_kind =
            clang_getCursorKind( sem_par_csr );
          if ( sem_par_kind == CXCursor_TranslationUnit )
            is_reserved = true;
          break;
        default:
          /* suppress warning */;
      } // switch
    }
  }
  else if ( lang == CXLanguage_CPlusPlus && strstr( name, "__" ) != NULL ) {
    is_reserved = true;
  }

done:
  clang_disposeString( name_cxs );
  return is_reserved;
}

bool tidy_Cursor_isSpellingEqualTo( CXCursor cursor, char const *value ) {
  assert( value != NULL );

  CXString const    cxs = clang_getCursorSpelling( cursor );
  char const *const s = clang_getCString( cxs );
  bool const        is_equal = s != NULL && strcmp( s, value ) == 0;

  clang_disposeString( cxs );
  return is_equal;
}

bool tidy_Cursor_isTemplateSpecializationOf( CXCursor cursor,
                                             CXCursor template_csr ) {
  template_csr = clang_getSpecializedCursorTemplate( template_csr );
  if ( !tidy_Cursor_isInvalid( template_csr ) ) {
    template_csr = clang_getCanonicalCursor( template_csr );
    if ( clang_equalCursors( cursor, template_csr ) )
      return true;
  }
  return false;
}

bool tidy_Cursor_isTypeComplete( CXCursor cursor ) {
  CXType type = clang_getCursorType( cursor );
  type = clang_getCanonicalType( type );
  return clang_Type_getSizeOf( type ) >= 0;
}

bool tidy_Cursor_isTypeAliasOf( CXCursor alias_csr, CXCursor underlying_csr ) {
  enum CXCursorKind const kind = clang_getCursorKind( alias_csr );
  if ( kind != CXCursor_TypedefDecl && kind != CXCursor_TypeAliasDecl )
    return false;

  CXType alias_type = clang_getTypedefDeclUnderlyingType( alias_csr );
  alias_type = clang_getCanonicalType( alias_type );

  CXType underlying_type = clang_getCursorType( underlying_csr );
  underlying_type = clang_getCanonicalType( underlying_type );

  if ( clang_equalTypes( alias_type, underlying_type ) )
    return true;

  alias_csr = clang_getTypeDeclaration( alias_type );
  if ( unlikely( tidy_Cursor_isInvalid( alias_csr ) ) )
    return false;                       // LCOV_EXCL_LINE

  CXCursor spec_csr = clang_getSpecializedCursorTemplate( alias_csr );
  if ( !tidy_Cursor_isInvalid( spec_csr ) )
    alias_csr = spec_csr;

  spec_csr = clang_getSpecializedCursorTemplate( underlying_csr );
  if ( !tidy_Cursor_isInvalid( spec_csr ) )
    underlying_csr = spec_csr;          // LCOV_EXCL_LINE

  return clang_equalCursors( alias_csr, underlying_csr );
}

CXCursor tidy_Cursor_skipUnexposedDown( CXCursor cursor ) {
  while ( clang_isUnexposed( clang_getCursorKind( cursor ) ) )
    cursor = tidy_Cursor_getFirstChild( cursor );
  return cursor;
}

char* tidy_dupCString( CXString cxs ) {
  char const *const cs = clang_getCString( cxs );
  char *const rv_cs = null_or_empty( cs ) ? NULL : strdup_or_exit( cs );
  clang_disposeString( cxs );
  return rv_cs;
}

CXString tidy_File_getRealPathName( CXFile file ) {
  assert( file != NULL );

  CXString          abs_path_cxs = clang_File_tryGetRealPathName( file );
  char const *const abs_path = clang_getCString( abs_path_cxs );

  if ( unlikely( null_or_empty( abs_path ) ) ) {
    // LCOV_EXCL_START
    clang_disposeString( abs_path_cxs );
    abs_path_cxs = clang_getFileName( file );
    // LCOV_EXCL_STOP
  }

  return abs_path_cxs;
}

fnv1a_t tidy_FileUniqueID_hash( CXFileUniqueID const *fuid ) {
  fnv1a_t hash = FNV1A_INIT;
  for ( unsigned i = 0; i < ARRAY_SIZE( ((CXFileUniqueID*)0)->data ); ++i )
    hash = fnv1a64_mem( hash, &fuid->data[i], sizeof fuid->data[i] );
  return hash;
}

CXCursor tidy_getCursorByName( char const *name, CXCursor scope_csr ) {
  assert( name != NULL );

  getCursorByName_data gcbnd = {
    .find_name = name,
    .found_csr = clang_getNullCursor(),
    .skip_csr = clang_getNullCursor()
  };

  while ( !tidy_Cursor_isInvalid( scope_csr ) ) {
    clang_visitChildren( scope_csr, &getCursorByName_visitor, &gcbnd );
    if ( !clang_Cursor_isNull( gcbnd.found_csr ) )
      return gcbnd.found_csr;
    enum CXCursorKind const kind = clang_getCursorKind( scope_csr );
    if ( kind == CXCursor_TranslationUnit )
      break;
    enum CXLanguageKind const lang = clang_getCursorLanguage( scope_csr );
    gcbnd.cxx_recurse_into_scope = lang == CXLanguage_CPlusPlus;
    gcbnd.skip_csr = scope_csr;
    scope_csr = clang_getCursorSemanticParent( scope_csr );
  } // while

  return (CXCursor){ .kind = CXCursor_NoDeclFound };
}

CXSourceRange tidy_getCursorExtent( CXCursor cursor ) {
  CXSourceRange const range = clang_getCursorExtent( cursor );
  CXSourceLocation    start_sloc = clang_getRangeStart( range );
  CXSourceLocation    end_sloc = clang_getRangeEnd( range );

  CXFile start_file, end_file;
  unsigned start_offset, end_offset;

  clang_getFileLocation(
    start_sloc, &start_file, /*line=*/NULL, /*column=*/NULL, &start_offset
  );
  clang_getFileLocation(
    end_sloc, &end_file, /*line=*/NULL, /*column=*/NULL, &end_offset
  );

  if ( unlikely( start_file == NULL || start_file != end_file ) )
    return range;                       // LCOV_EXCL_LINE

  CXTranslationUnit const tu = clang_Cursor_getTranslationUnit( cursor );

  start_sloc = clang_getLocationForOffset( tu, start_file, start_offset );
  end_sloc   = clang_getLocationForOffset( tu, end_file, end_offset );

  return clang_getRange( start_sloc, end_sloc );
}

CXFile tidy_getCursorLocation_File( CXCursor cursor ) {
  CXSourceLocation const  sloc = clang_getCursorLocation( cursor );
  CXFile                  file = tidy_getSpellingLocation_File( sloc );

  if ( file == NULL ) {
    //
    // If tidy_getSpellingLocation_File() returns a NULL file, it can mean that
    // the symbol was formed via preprocessor token pasting, e.g., foo_ ## bar.
    // Fall back to tidy_getFileLocation_File().
    //
    file = tidy_getFileLocation_File( sloc );
  }

  return file;
}

char* tidy_getCursorUSR( CXCursor cursor ) {
  cursor = clang_getCanonicalCursor( cursor );

  //
  // For a member of an implicit class template instantiation, use the member
  // of the template it was instantiated from so that both have the same key.
  //
  for (;;) {
    CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( cursor );
    if ( tidy_Cursor_isInvalid( tmpl_csr ) )
      break;
    cursor = clang_getCanonicalCursor( tmpl_csr );
  } // for


  if ( !tidy_Cursor_isOrInClassTemplate( cursor ) ) {
    CXString const usr_cxs = clang_getCursorUSR( cursor );
    char *const usr = tidy_dupCString( usr_cxs );
    if ( usr != NULL )
      return usr;
  }

  //
  // For some cursor kinds, libclang returns an empty string for its USR.  But
  // we _really_ want a USR, so sythesize our own using the cursor's location.
  //
  CXSourceLocation const sloc = clang_getCursorLocation( cursor );
  CXFile file;
  unsigned line, col;
  clang_getSpellingLocation( sloc, &file, &line, &col, /*offset=*/NULL );
  if ( unlikely( file == NULL ) )
    return NULL;                        // LCOV_EXCL_LINE

  CXString const    path_cxs = clang_getFileName( file );
  char const *const path_cs = path_no_dot_slash( clang_getCString( path_cxs ) );
  CXString const    label_cxs = clang_getCursorSpelling( cursor );
  char const *const label_cs = clang_getCString( label_cxs );

  char *usr = NULL;
  asprintf_or_exit( &usr, "tidy:%s@%u@%u@%s", path_cs, line, col, label_cs );

  clang_disposeString( label_cxs );
  clang_disposeString( path_cxs );
  return usr;
}

CXFileUniqueID tidy_getFileUniqueID( CXFile file ) {
  assert( file != NULL );

  CXFileUniqueID fuid;
  if ( unlikely( clang_getFileUniqueID( file, &fuid ) != 0 ) ) {
    // LCOV_EXCL_START
    // clang_getFileUniqueID() failed, but we still want an ID: get a hash of
    // its full path.
    CXString const    abs_path_cxs = tidy_File_getRealPathName( file );
    char const *const abs_path = clang_getCString( abs_path_cxs );
    fnv1a_t const     hash = fnv1a_str( abs_path );

    clang_disposeString( abs_path_cxs );

    fuid = (CXFileUniqueID){
      .data = { STATIC_CAST( CXFileUniqueID_data_t, hash ) }
    };
    // LCOV_EXCL_STOP
  }
  return fuid;
}

CXToken const* tidy_Token_getNext( CXToken const tokens[], unsigned token_count,
                                   unsigned *ptoken_idx ) {
  assert( ptoken_idx != NULL );

  CXToken const *pnext_token = NULL;
  unsigned i;

  for ( i = *ptoken_idx + 1; i < token_count; ++i ) {
    CXTokenKind const token_kind = clang_getTokenKind( tokens[i] );
    if ( token_kind != CXToken_Comment ) {
      pnext_token = &tokens[i];
      break;
    }
  } // for

  *ptoken_idx = i;
  return pnext_token;
}

CXToken const* tidy_Token_getPrev( CXToken const tokens[], int *ptoken_idx ) {
  assert( ptoken_idx != NULL );

  CXToken const *pprev_token = NULL;
  int i;

  for ( i = *ptoken_idx - 1; i >= 0; --i ) {
    CXTokenKind const token_kind = clang_getTokenKind( tokens[i] );
    if ( token_kind != CXToken_Comment ) {
      pprev_token = &tokens[i];
      break;
    }
  } // for

  *ptoken_idx = i;
  return pprev_token;
}

CXCursor tidy_Token_getScopedNameCursor( CXTranslationUnit tu,
                                         CXToken const tokens[],
                                         unsigned token_count,
                                         unsigned *ptoken_idx,
                                         CXCursor scope_csr,
                                         enum CXLanguageKind lang ) {
  assert( ptoken_idx != NULL );
  unsigned token_idx = *ptoken_idx;

  CXCursor rv_csr =
    tidy_getCursorByNameToken( tu, tokens[ *ptoken_idx ], scope_csr );

  if ( lang == CXLanguage_CPlusPlus ) {
    while ( !tidy_Cursor_isInvalid( rv_csr ) ) {
      unsigned next_idx = token_idx;
      CXToken const *t;

      // Look for "::".
      if ( (t = tidy_Token_getNext( tokens, token_count, &next_idx )) == NULL )
        break;
      if ( !tidy_Token_isScopeQualifier( tu, *t ) )
        break;

      // Look for an identifier.
      if ( (t = tidy_Token_getNext( tokens, token_count, &next_idx )) == NULL )
        break;
      CXCursor const next_csr = tidy_getCursorByNameToken( tu, *t, rv_csr );
      if ( tidy_Cursor_isInvalid( next_csr ) )
        break;                          // LCOV_EXCL_LINE

      rv_csr = next_csr;
      token_idx = next_idx;
    } // while

    *ptoken_idx = token_idx;
  }

  return rv_csr;
}

bool tidy_Token_isScopeQualifier( CXTranslationUnit tu, CXToken token ) {
  CXTokenKind const token_kind = clang_getTokenKind( token );
  if ( token_kind != CXToken_Punctuation )
    return false;
  return tidy_Token_isSpellingEqualTo( tu, token, "::" );
}

bool tidy_Token_isSpellingEqualTo( CXTranslationUnit tu, CXToken token,
                                   char const *value ) {
  assert( value != NULL );

  CXString const    token_cxs = clang_getTokenSpelling( tu, token );
  char const *const token_cs = clang_getCString( token_cxs );
  int const         cmp = strcmp( token_cs, value );

  clang_disposeString( token_cxs );
  return cmp == 0;
}

int tidy_Token_isSpellingEqualToAny_impl( CXTranslationUnit tu, CXToken token,
                                          char const *values[] ) {
  assert( values != NULL );

  CXString const    token_cxs = clang_getTokenSpelling( tu, token );
  char const *const token_cs = clang_getCString( token_cxs );

  int equal_idx = -1;

  for ( int i = 0; values[i] != NULL; ++i ) {
    if ( strcmp( token_cs, values[i] ) == 0 ) {
      equal_idx = i;
      break;
    }
  } // for

  clang_disposeString( token_cxs );
  return equal_idx;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/// @cond DOXYGEN_IGNORE


extern inline CXCursor tidy_Cursor_getCanonicalTypeDeclaration( CXCursor );
extern inline bool tidy_Cursor_isInvalid( CXCursor );
extern inline int tidy_FileUniqueID_cmp( CXFileUniqueID const*,
                                         CXFileUniqueID const* );
extern inline CXFile tidy_getFileLocation_File( CXSourceLocation );
extern inline CXFile tidy_getSpellingLocation_File( CXSourceLocation );
extern inline unsigned tidy_getSpellingLocation_offset( CXSourceLocation );

/// @endcond

/* vim:set et sw=2 ts=2: */
