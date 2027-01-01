/*
**      include-tidy -- #include tidier
**      src/cfg.c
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
 * Defines functions for reading and querying an **include-tidy**
 * configuration file.
 */

// local
#include "pjl_config.h"
#include "cfg.h"
#include "array.h"
#include "bit_util.h"
#include "cli_options.h"
#include "cli_util.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "include-tidy.h"
#include "include.h"
#include "lang.h"
#include "options.h"
#include "path_util.h"
#include "print.h"
#include "source.h"
#include "str_util.h"
#include "strbuf.h"
#include "test_util.h"
#include "toml_lite.h"
#include "type_traits.h"
#include "util.h"
#include "verbose.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <errno.h>
#include <fnmatch.h>
#if HAVE_PWD_H
# include <pwd.h>                       /* getpwuid() */
#endif /* HAVE_PWD_H */
#include <stdbool.h>
#include <stddef.h>                     /* unreachable() */
#include <stdio.h>
#include <stdlib.h>                     /* getenv(), ... */
#include <string.h>
#include <sysexits.h>
#include <unistd.h>                     /* geteuid() */

/// @endcond

/**
 * @addtogroup config-file-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

/**
 * The maximum number of configuration file layers.
 *
 * @sa cfg_file_find()
 * @sa cfg_read_files()
 */
#define CFG_LAYER_MAX             4

/**
 * The name of the **include-tidy** table.
 */
#define TABLE_TIDY_NAME           "include-tidy"

////////// enums //////////////////////////////////////////////////////////////

/**
 * Options for the cfg_open() function.
 */
enum cfg_opts {
  CFG_OPT_ERROR_IS_FATAL = 1 << 0,      ///< An error is fatal.
  CFG_OPT_IGNORE_ENOENT  = 1 << 1       ///< Ignore file not found.
};

/**
 * Attributes for a source file in a configuration file.
 *
 * @note Only #ATTR_HEADER_FIRST and #ATTR_HEADER_KEEP can be combined.
 */
enum cfg_source_attr {
  ATTR_NONE         = 0,                ///< No attribute.
  ATTR_IGNORE       = 1 << 0,           ///< Ignore this path.
  ATTR_HEADER_ELIDE = 1 << 1,           ///< Elide header even if needed.
  ATTR_HEADER_FIRST = 1 << 2,           ///< Put this header first.
  ATTR_HEADER_KEEP  = 1 << 3,           ///< Keep header even if unneeded.
};

/**
 * Table kind.
 */
enum cfg_table_kind {
  TABLE_NONE    = 0,                    ///< No table.
  TABLE_TIDY    = 1 << 0,               ///< The `include-tidy` table.
  TABLE_HEADER  = 1 << 1,               ///< Header table.
  TABLE_SOURCE  = 1 << 2,               ///< Source table.
  TABLE_SYMBOL  = 1 << 3                ///< Symbol table.
};

/// @cond DOXYGEN_IGNORE
#define TABLE_HEADER_OR_SOURCE      (TABLE_HEADER | TABLE_SOURCE)
#define TABLE_TIDY_HEADER_OR_SOURCE (TABLE_TIDY | TABLE_HEADER_OR_SOURCE)
/// @endcond

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct  cfg_key           cfg_key;
typedef enum    cfg_opts          cfg_opts;
typedef struct  cfg_parse_fn_args cfg_parse_fn_args;
typedef struct  cfg_source        cfg_source;
typedef enum    cfg_source_attr   cfg_source_attr;
typedef struct  cfg_source_log    cfg_source_log;
typedef struct  cfg_source_scope  cfg_source_scope;
typedef struct  cfg_symbol        cfg_symbol;
typedef struct  cfg_symbol_scope  cfg_symbol_scope;
typedef struct  cfg_symbol_log    cfg_symbol_log;
typedef enum    cfg_table_kind    cfg_table_kind;

/**
 * Signature for a function that parses the value of a configuration key.
 *
 * @note Functions ending in `_string` are functions that assume the \ref
 * toml_value::type "type" of \a value is #TOML_STRING.
 *
 * @param cfg The configuration arguments to use.
 */
typedef void (*cfg_parse_fn)( cfg_parse_fn_args const *cfg );

////////// structs ////////////////////////////////////////////////////////////

/**
 * Configuration key (in a table).
 */
struct cfg_key {
  char const     *name;                 ///< Key name.
  cfg_table_kind  ok_table_kinds;       ///< Table kind(s) OK in.
  cfg_parse_fn    parse_fn;             ///< Value parsing function.
};

/**
 * Arguments to a cfg_parse_fn.
 */
struct cfg_parse_fn_args {
  char const       *cfg_path;           ///< Configuration file path.
  unsigned          layer_id;           ///< Current configuration file layer.
  toml_table const *table;              ///< Current table.
  toml_key const   *key;                ///< Current key.
  toml_value const *value;              ///< Value to parse.
};

/**
 * A record of what the current configuration layer did to a set of attributes.
 *
 * @remarks
 * @parblock
 * Within a single configuration file, settings that conflict are an error;
 * between configuration files, they aren't: the higher-priority file simply
 * overrides the setting of the lower-priority one.
 *
 * A single "last layer that modified" isn't enough to tell the two apart since
 * the attributes being set may be inherited from a lower-priority layer, so
 * what the current layer did is recorded per-attribute.
 * @endparblock
 */
struct cfg_source_log {
  unsigned        layer_id;           ///< Layer that the masks are for.
  cfg_source_attr set_attr;           ///< Attributes set by \ref layer_id.
  cfg_source_attr cleared_attr;       ///< Attributes cleared by \ref layer_id.
};

/**
 * A configuration file source path.
 *
 * @remarks
 * @parblock
 * A source path can have \ref attr "attributes" and either:
 *
 *  + An \ref assoc_rel_path "associated header" (but only if \ref rel_path is
 *    _not_ a header); or:
 *
 *  + A \ref proxy_rel_path "proxy" (but only if \a ref rel_path _is_ a
 *    header).
 *
 * @endparblock
 */
struct cfg_source {
  /**
   * The relative path.
   *
   * @note
   * @parblock
   * This member _must_ be declared first since both comparison and hash
   * functions rely on C11 §6.7.2.1¶15:
   *
   * > Within a structure object, the ... members ... have addresses that
   * > increase in the order in which they are declared. A pointer to a
   * > structure object ... points to its initial member ... and vice versa.
   * > There may be unnamed padding within a structure object, but not at its
   * > beginning.
   *
   * @endparblock
   */
  char const   *rel_path;

  /**
   * Associated header's path, if any.
   *
   * @note Mutually exclusive with \ref proxy_rel_path.
   */
  char const   *assoc_rel_path;

  /**
   * Relative path of the header that is the proxy for \ref rel_path, if any.
   *
   * @par Example
   * @parblock
   * Given:
   *
   *      [pjl_config.h]
   *      proxy-includes = [
   *        "attribute.h",
   *        "config.h"
   *      ]
   *
   * the proxy header for `attribute.h` and `config.h` is `pjl_config.h`
   * meaning that all symbols declared in either of those headers are
   * considered declared in `pjl_config.h` instead.  Therefore, if a source
   * file includes `pjl_config.h`, it does not need to include any header for
   * which it is a proxy.
   * @endparblock
   *
   * @note Mutually exclusive with \ref assoc_rel_path.
   */
  char const     *proxy_rel_path;

  /**
   * In addition to \ref attr, a configuration file source path can have
   * additional attributes that are scoped only to specific relative paths.
   *
   * @par Example
   * @parblock
   * Given:
   *
   *      [cdecl_parser.h]
   *      keep-includes = "c_type.h"
   *
   * this will create a `cfg_source` entry (shown as JSON):
   *
   *      {
   *        rel_path: "c_type.h",
   *        scope_set: {
   *          rel_path: "cdecl_parser.h",
   *          attr: ATTR_HEADER_KEEP
   *        },
   *        attr: ATTR_NONE
   *      }
   *
   * @endparblock
   *
   * @note Elements are of type cfg_source_scope.
   */
  hash_table_t    scope_set;

  cfg_source_attr attr;                 ///< Attributes, if any.
  cfg_source_log  log;                  ///< What the layer did to \ref attr.
  unsigned        proxy_layer_id;       ///< Layer that set \a proxy_rel_path.
};

/**
 * A relative path (a "scope") for which an attributes applies.
 *
 * @sa cfg_source::scope_set
 */
struct cfg_source_scope {
  /**
   * The relative path of the file being tidied for which \ref attr applies.
   *
   * @note
   * @parblock
   * This member _must_ be declared first since both comparison and hash
   * functions rely on C11 §6.7.2.1¶15:
   *
   * > Within a structure object, the ... members ... have addresses that
   * > increase in the order in which they are declared. A pointer to a
   * > structure object ... points to its initial member ... and vice versa.
   * > There may be unnamed padding within a structure object, but not at its
   * > beginning.
   *
   * @endparblock
   */
  char const     *rel_path;

  cfg_source_attr attr;                 ///< The attribute that applies.
  cfg_source_log  log;                  ///< What the layer did to \ref attr.
};

/**
 * A record of what the current configuration layer did to a cfg_symbol.
 *
 * @remarks
 * @parblock
 * Within a single configuration file, settings that conflict are an error;
 * between configuration files, they aren't: the higher-priority file simply
 * overrides the setting of the lower-priority one.
 *
 * Ignoring a symbol conflicts with adding headers to it and with un-ignoring
 * it.  Whether a symbol is ignored or has headers can be inherited from a
 * lower-priority layer, so what the current layer did is recorded separately.
 * @endparblock
 */
struct cfg_symbol_log {
  unsigned  layer_id;                   ///< Layer that created this log.
  bool      ignored;                    ///< Did \ref layer_id ignore it?
  bool      unignored;                  ///< Did \ref layer_id un-ignore it?
  bool      has_headers;                ///< Did \ref layer_id add headers?
  bool      has_scopes;                 ///< Did \ref layer_id add scopes?
};

/**
 * A configuration file symbol.
 *
 * @remarks
 * @parblock
 * A symbol can either:
 *
 *  + Have a set of header files since they are declared in all of them, e.g.,
 *    `NULL` and `size_t`; or:
 *
 *  + Be ignored.
 *
 * @endparblock
 *
 * @par Example
 *
 *      [NULL]
 *      declaring-includes = [
 *        "stddef.h",
 *        "stdlib.h",
 *        "stdio.h",
 *        "string.h",
 *        "locale.h",
 *        "time.h",
 *        "wchar.h",
 *      ]
 */
struct cfg_symbol {
  /**
   * Symbol name.
   *
   * @note
   * @parblock
   * This member _must_ be declared first since both comparison and hash
   * functions rely on C11 §6.7.2.1¶15:
   *
   * > Within a structure object, the ... members ... have addresses that
   * > increase in the order in which they are declared. A pointer to a
   * > structure object ... points to its initial member ... and vice versa.
   * > There may be unnamed padding within a structure object, but not at its
   * > beginning.
   *
   * @endparblock
   */
  char const     *sym_name;

  /**
   * An array of header relative paths that declare \ref sym_name.
   *
   * @note An array is used since the order is significant.
   */
  array_t         header_rel_paths;

  /**
   * Alternatively to \ref is_ignored, a configuration file source path can
   * specify that a symbol is ignored only to specific relative paths.
   *
   * @note Elements are of type cfg_symbol_scope.
   */
  hash_table_t    scope_set;

  bool            is_ignored;           ///< Is this symbol ignored everywhere?
  cfg_symbol_log  log;                  ///< What the layer did to the symbol.
};

/**
 * A relative path (a "scope") for which "ignore" applies.
 *
 * @sa cfg_symbol::scope_set
 */
struct cfg_symbol_scope {
  /**
   * Path.
   *
   * @note
   * @parblock
   * This member _must_ be declared first since both comparison and hash
   * functions rely on C11 §6.7.2.1¶15:
   *
   * > Within a structure object, the ... members ... have addresses that
   * > increase in the order in which they are declared. A pointer to a
   * > structure object ... points to its initial member ... and vice versa.
   * > There may be unnamed padding within a structure object, but not at its
   * > beginning.
   *
   * @endparblock
   */
  char const *rel_path;

  unsigned    layer_id;                 ///< Layer that created this scope.
};

////////// local functions ////////////////////////////////////////////////////

static void         add_c_includes_parse( cfg_parse_fn_args const* );
static void         add_cxx_includes_parse( cfg_parse_fn_args const* );
static void         align_column_parse( cfg_parse_fn_args const* );
static void         all_includes_parse( cfg_parse_fn_args const* );
static void         associated_header_parse( cfg_parse_fn_args const* );
static void         color_parse( cfg_parse_fn_args const* );
static void         comment_style_parse( cfg_parse_fn_args const* );
static void         comment_symbols_parse( cfg_parse_fn_args const* );

NODISCARD
static FILE*        cfg_open( char const*, cfg_opts );

static void         cfg_source_attr_merge( cfg_parse_fn_args const*,
                                           char const*, bool, cfg_source_attr*,
                                           cfg_source_attr, cfg_source_log* );

static char const*  cfg_source_attr_str( cfg_source_attr );
static void         cfg_source_cleanup( cfg_source* );

NODISCARD
static cfg_source*  cfg_source_find_or_add( cfg_parse_fn_args const*,
                                            char const*, bool* );

static void         cfg_source_scope_cleanup( cfg_source_scope* );

static void         cfg_symbol_cleanup( cfg_symbol* );
static void         cfg_symbol_scope_cleanup( cfg_symbol_scope* );

NODISCARD
static cfg_symbol*  cfg_symbol_insert( cfg_parse_fn_args const*, char const*,
                                       bool* );

static void         declares_symbols_parse( cfg_parse_fn_args const* );
static void         declares_symbols_parse_string( cfg_parse_fn_args const* );
static void         declaring_includes_parse( cfg_parse_fn_args const* );
static void         declaring_includes_parse_string( cfg_parse_fn_args const* );
static void         elide_includes_parse( cfg_parse_fn_args const* );
static void         elide_include_parse_string( cfg_parse_fn_args const* );
static void         error_parse( cfg_parse_fn_args const* );
static void         first_include_parse( cfg_parse_fn_args const* );

NODISCARD
static char const*  home_dir( void );

static void         ignore_path_parse( cfg_parse_fn_args const* );
static void         ignore_paths_parse( cfg_parse_fn_args const* );
static void         ignore_paths_parse_string( cfg_parse_fn_args const* );
static void         ignore_symbol_parse( cfg_parse_fn_args const* );
static void         ignore_symbols_parse( cfg_parse_fn_args const* );
static void         ignore_symbols_parse_string( cfg_parse_fn_args const* );
static void         keep_include_parse( cfg_parse_fn_args const* );
static void         keep_includes_parse( cfg_parse_fn_args const* );
static void         keep_includes_parse_string( cfg_parse_fn_args const* );
static void         line_length_parse( cfg_parse_fn_args const* );
static void         print_invalid_value( cfg_parse_fn_args const*,
                                         toml_value const*, toml_type );
static void         proxy_includes_parse( cfg_parse_fn_args const* );
static void         proxy_includes_parse_string( cfg_parse_fn_args const* );
static void         stats_print( verbose_stat_ctx* );
static void         std_c_includes_parse( cfg_parse_fn_args const* );
static void         std_cxx_includes_parse( cfg_parse_fn_args const* );
static void         toml_value_print( toml_value const*, FILE* );

////////// local constants ////////////////////////////////////////////////////

/**
 * Configuration keys.
 */
static cfg_key const CFG_KEYS[] = {
  { "add-c-includes",
    TABLE_TIDY,
    &add_c_includes_parse
  },

  { "add-cxx-includes",
    TABLE_TIDY,
    &add_cxx_includes_parse
  },

  { "align-column",
    TABLE_TIDY,
    &align_column_parse
  },

  { "all-includes",
    TABLE_TIDY,
    &all_includes_parse
  },

  { "associated-header",
    TABLE_SOURCE,
    &associated_header_parse
  },

  { "color",
    TABLE_TIDY,
    &color_parse
  },

  { "comment-style",
    TABLE_TIDY,
    &comment_style_parse
  },

  { "comment-symbols",
    TABLE_TIDY,
    &comment_symbols_parse
  },

  { "declares-symbols",
    TABLE_HEADER,
    &declares_symbols_parse
  },

  { "declaring-includes",
    TABLE_SYMBOL,
    &declaring_includes_parse
  },

  { "elide-includes",
    TABLE_TIDY_HEADER_OR_SOURCE,
    &elide_includes_parse
  },

  { "error",
    TABLE_TIDY,
    &error_parse
  },

  { "first-include",
    TABLE_HEADER,
    &first_include_parse
  },

  { "ignore-path",
    TABLE_HEADER_OR_SOURCE,
    &ignore_path_parse
  },

  { "ignore-paths",
    TABLE_TIDY,
    &ignore_paths_parse
  },

  { "ignore-symbol",
    TABLE_SYMBOL,
    &ignore_symbol_parse
  },

  { "ignore-symbols",
    TABLE_TIDY_HEADER_OR_SOURCE,
    &ignore_symbols_parse
  },

  { "keep-include",
    TABLE_HEADER,
    &keep_include_parse
  },

  { "keep-includes",
    TABLE_TIDY_HEADER_OR_SOURCE,
    &keep_includes_parse
  },

  { "line-length",
    TABLE_TIDY,
    &line_length_parse
  },

  { "proxy-includes",
    TABLE_HEADER,
    &proxy_includes_parse
  },

  { "std-c-includes",
    TABLE_TIDY,
    &std_c_includes_parse
  },

  { "std-cxx-includes",
    TABLE_TIDY,
    &std_cxx_includes_parse
  },
};

/**
 * Strings for table kinds.
 */
static char const *const TABLE_KINDS[] = {
  [ TABLE_NONE ]                  = "none",
  [ TABLE_TIDY ]                  = TABLE_TIDY_NAME,
  [ TABLE_HEADER ]                = "header",
  [ TABLE_HEADER_OR_SOURCE ]      = "header or source",
  [ TABLE_SOURCE ]                = "source",
  [ TABLE_TIDY_HEADER_OR_SOURCE ] = TABLE_TIDY_NAME ", heeader, or source",
  [ TABLE_SYMBOL ]                = "symbol"
};

////////// local variables ////////////////////////////////////////////////////

static hash_table_t cfg_source_set;       ///< Set of configuration sources.
static hash_table_t cfg_symbol_set;       ///< Set of configuration symbols.
static unsigned     error_count;          ///< Configuration file error count.
static unsigned     warning_count;        ///< Configuration file warning count.

/**
 * Standard-ish C include files.
 */
static array_t      std_c_includes = ARRAY_INIT( sizeof(char*) );

/**
 * Standard C++ include files.
 */
static array_t      std_cxx_includes = ARRAY_INIT( sizeof(char*) );

////////// inline functions ///////////////////////////////////////////////////

/**
 * Starts \a log over if it's for a layer other than \a layer_id.
 *
 * @param log The cfg_source_log to roll.
 * @param layer_id The current layer.
 */
static inline void cfg_source_log_roll( cfg_source_log *log,
                                        unsigned layer_id ) {
  if ( log->layer_id != layer_id )
    *log = (cfg_source_log){ .layer_id = layer_id };
}

/**
 * Starts \a log over if it's for a layer other than \a layer_id.
 *
 * @param log The cfg_symbol_log to roll.
 * @param layer_id The current layer.
 */
static inline void cfg_symbol_log_roll( cfg_symbol_log *log,
                                        unsigned layer_id ) {
  if ( log->layer_id != layer_id )
    *log = (cfg_symbol_log){ .layer_id = layer_id };
}

/**
 * Gets whether \a table_name is #TABLE_TIDY_NAME.
 *
 * @param table_name A table's name.
 * @return Returns `true` only if \a table_name is #TABLE_TIDY_NAME.
 */
NODISCARD
static bool is_include_tidy_table( char const *table_name ) {
  return strcmp( table_name, TABLE_TIDY_NAME ) == 0;
}

////////// local TOML type parsing functions //////////////////////////////////

/**
 * Parses a TOML bool value.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param *rv_bool Receives the bool value.
 * @return Returns `true` only if a bool was parsed successfully.
 */
NODISCARD
static bool toml_bool_parse( cfg_parse_fn_args const *cfg, bool *rv_bool ) {
  assert( cfg != NULL );
  assert( rv_bool != NULL );

  if ( cfg->value->type != TOML_BOOL ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_BOOL );
    return false;
  }

  *rv_bool = cfg->value->b;
  return true;
}

/**
 * Parses a TOML integer value.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param value_min The minimum allowed value.
 * @param value_max The maximum allowed value.
 * @param rv_int Receives the integer value.
 * @return Returns `true` only if an integer was parsed successfully and in
 * range.
 */
NODISCARD
static bool toml_int_parse( cfg_parse_fn_args const *cfg, long value_min,
                            long value_max, long *rv_int ) {
  assert( cfg != NULL );
  assert( rv_int != NULL );

  if ( cfg->value->type != TOML_INT ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_INT );
    return false;
  }
  if ( cfg->value->i < value_min || cfg->value->i > value_max ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_INT );
    EPRINTF( "; must be %ld-%ld\n", value_min, value_max );
    return false;
  }

  *rv_int = cfg->value->i;
  return true;
}

/**
 * Parses a TOML array of strings values.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rv_array Receives the parsed array.
 * @return Returns `true` only if an array of strings was parsed successfully.
 *
 * @sa toml_string_or_string_array_parse()
 * @sa toml_string_parse()
 */
NODISCARD
static bool toml_string_array_parse( cfg_parse_fn_args const *cfg,
                                     array_t *rv_array ) {
  assert( cfg != NULL );
  assert( rv_array != NULL );

  if ( cfg->value->type != TOML_ARRAY ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_ARRAY );
    return false;
  }

  array_t array = ARRAY_INIT( sizeof(char*) );
  bool    ok = true;

  if ( cfg->value->a.size > 0 ) {
    array_reserve( &array, cfg->value->a.size );

    for ( unsigned i = 0; i < cfg->value->a.size; ++i ) {
      toml_value *const a_value = &cfg->value->a.values[i];
      if ( a_value->type != TOML_STRING ) {
        print_invalid_value( cfg, a_value, TOML_STRING );
        ok = false;
        continue;
      }
      *(char**)array_push_back( &array ) = str_move( &a_value->s );
    } // for
  }

  if ( ok )
    *rv_array = array;
  else
    array_cleanup( &array, &free_pptr );

  return ok;
}

/**
 * Parses either a TOML string value or an array of string values.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param parse_fn The parse function to use.
 *
 * @sa toml_string_array_parse()
 * @sa toml_string_parse()
 */
static
void toml_string_or_string_array_parse( cfg_parse_fn_args const *cfg,
                                        cfg_parse_fn parse_fn ) {
  assert( cfg != NULL );
  assert( parse_fn != NULL );

  switch ( cfg->value->type ) {
    case TOML_STRING:
      (*parse_fn)( cfg );
      break;

    case TOML_ARRAY:
      for ( unsigned i = 0; i < cfg->value->a.size; ++i ) {
        toml_value const *const a_value = &cfg->value->a.values[i];
        if ( a_value->type != TOML_STRING ) {
          print_invalid_value( cfg, a_value, TOML_STRING );
          continue;
        }
        cfg_parse_fn_args const a_value_config = {
          .cfg_path = cfg->cfg_path,
          .table = cfg->table,
          .key = cfg->key,
          .value = a_value
        };
        (*parse_fn)( &a_value_config );
      } // for
      break;

    default:
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col, ""
      );
      toml_value_print( cfg->value, stderr );
      EPRINTF(
        ": invalid value for \"%s\"; expected string or array\n",
        cfg->key->name
      );
      ++error_count;
  } // switch
}

/**
 * Parses a TOML string value.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rv_string Receives a pointer to the string.
 * @return Returns `true` only if a string was parsed successfully.
 *
 * @sa toml_string_array_parse()
 * @sa toml_string_or_string_array_parse()
 */
NODISCARD
static bool toml_string_parse( cfg_parse_fn_args const *cfg,
                               char const **rv_string ) {
  assert( cfg != NULL );
  assert( rv_string != NULL );

  if ( cfg->value->type != TOML_STRING ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    return false;
  }

  *rv_string = cfg->value->s;
  return true;
}

////////// local functions ////////////////////////////////////////////////////

/**
 * Cleans-up all configuration data.
 */
static void cfg_cleanup( void ) {
  // LCOV_EXCL_START
  if ( IS_VERBOSE( STATISTICS ) &&
       (cfg_source_set.size > 0 || cfg_symbol_set.size > 0) ) {
    verbose_print_statistics( &stats_print );
  }
  // LCOV_EXCL_STOP

  ht_table_cleanup(
    &cfg_source_set, POINTER_CAST( ht_free_fn_t, &cfg_source_cleanup )
  );
  ht_table_cleanup(
    &cfg_symbol_set, POINTER_CAST( ht_free_fn_t, &cfg_symbol_cleanup )
  );
  array_cleanup( &std_c_includes, &free_pptr );
  array_cleanup( &std_cxx_includes, &free_pptr );
}

/**
 * Finds and opens the configuration file.
 *
 * @remarks
 * @parblock
 * Configuration files are opened (if they exist) in this order:
 *
 *  1. The path given as the value for either the `--config` or `-c` command-
 *     line option.  (If specified, this path _must_ exist.)
 *  2. `$PWD/include-tidy.toml`.
 *  3. `$XDG_CONFIG_HOME/include-tidy/config.toml`.  If `XDG_CONFIG_HOME` is
 *     unset or empty, it defaults to `~/.config`.
 *  4. For each _path_ in a colon separated list of paths in `XDG_CONFIG_DIRS`,
 *     the first of <i>path</i><tt>/include-tidy/config.toml</tt> to exist and
 *     be readable.  If `XDG_CONFIG_DIRS` is unset or empty, it defaults to
 *     `/etc/xdg`.
 * @endparblock
 *
 * @param cfg_path The configuration file path.  May be NULL.
 * @param rv_path_buf A path to receive the path of the configuration file that
 * was found, if any.
 * @return Returns the `FILE*` for the configuration file if found or NULL if
 * not.
 */
NODISCARD
static FILE* cfg_file_find( char const *cfg_path, strbuf_t *rv_path_buf ) {
  assert( rv_path_buf != NULL );

  // This must be incremented in every case below and not just once initally
  // due to the fallthroughs between cases.
  static unsigned case_num = 1;

  FILE *cfg_file = NULL;
  strbuf_t path_buf = STRBUF_INIT();

  switch ( case_num ) {
    case 1:
      // Try --config/-c command-line option.
      ++case_num;
      cfg_file = cfg_open( cfg_path, CFG_OPT_ERROR_IS_FATAL );
      if ( cfg_file != NULL ) {
        strbuf_puts( &path_buf, cfg_path );
        break;
      }
      FALLTHROUGH;

    case 2:
      // Try $PWD/include-tidy.toml.
      ++case_num;
      size_t cwd_path_len;
      char const *const cwd_path = path_cwd( &cwd_path_len );
      strbuf_reset( &path_buf );
      strbuf_putsn( &path_buf, cwd_path, cwd_path_len );
      strbuf_paths( &path_buf, PACKAGE ".toml" );
      cfg_file = cfg_open( path_buf.str, CFG_OPT_IGNORE_ENOENT );
      if ( cfg_file != NULL )
        break;
      FALLTHROUGH;

    case 3:
      // Try $XDG_CONFIG_HOME/include-tidy/config.toml or
      // $HOME/.config/include-tidy/config.toml.
      ++case_num;
      strbuf_reset( &path_buf );
      char const *const cfg_home = null_if_empty( getenv( "XDG_CONFIG_HOME" ) );
      if ( cfg_home != NULL ) {
        strbuf_puts( &path_buf, cfg_home );
      }
      else {
        char const *const home = home_dir();
        if ( home != NULL ) {
          strbuf_puts( &path_buf, home );
          strbuf_paths( &path_buf, ".config" );
        }
      }
      if ( path_buf.len > 0 ) {
        strbuf_paths( &path_buf, PACKAGE );
        strbuf_paths( &path_buf, "config.toml" );
        cfg_file = cfg_open( path_buf.str, CFG_OPT_IGNORE_ENOENT );
        if ( cfg_file != NULL )
          break;
      }
      FALLTHROUGH;

    case 4:
      // Try $XDG_CONFIG_DIRS/include-tidy/config.toml or
      // /etc/xdg/include-tidy/config.toml.
      ++case_num;
      char const *cfg_dirs = null_if_empty( getenv( "XDG_CONFIG_DIRS" ) );
      if ( cfg_dirs == NULL ) {
        if ( (opt_test & TIDY_TEST_NO_ETC_XDG) != TIDY_TEST_NONE )
          break;
        cfg_dirs = "/etc/xdg";          // LCOV_EXCL_LINE
      }
      for (;;) {
        char const *const next_sep = strchr( cfg_dirs, ':' );
        size_t const dir_len = next_sep != NULL ?
          STATIC_CAST( size_t, next_sep - cfg_dirs ) :
          strlen( cfg_dirs );
        if ( dir_len > 0 ) {
          strbuf_reset( &path_buf );
          strbuf_putsn( &path_buf, cfg_dirs, dir_len );
          strbuf_paths( &path_buf, PACKAGE );
          strbuf_paths( &path_buf, "config.toml" );
          cfg_file = cfg_open( path_buf.str, CFG_OPT_IGNORE_ENOENT );
          if ( cfg_file != NULL )
            break;
        }
        if ( next_sep == NULL )
          break;
        cfg_dirs = next_sep + 1;
      } // for
  } // switch

  if ( cfg_file != NULL )
    *rv_path_buf = path_buf;
  else
    strbuf_cleanup( &path_buf );
  return cfg_file;
}

/**
 * Attempts to find the cfg_key having \a key_name.
 *
 * @param key_name The name of the configuration key to find.
 * @return Returns a pointer to the corresponding cfg_key or NULL if \a
 * key_name does not correspond to a cfg_key.
 */
NODISCARD
static cfg_key const* cfg_key_find( char const *key_name ) {
  assert( key_name != NULL );

  // For such a small set, linear search is good enough.
  FOREACH_ARRAY_ELEMENT( cfg_key, key, CFG_KEYS ) {
    if ( strcmp( key_name, key->name ) == 0 )
      return key;
  } // for

  return NULL;
}

/**
 * Tries to open a configuration file given by \a cfg_path.
 *
 * @param cfg_path The configuration file path.  May be NULL.
 * @param opts The configuration options, if any.
 * @return Returns a `FILE*` to the open file upon success or NULL upon either
 * error or if \a cfg_path is NULL.
 */
NODISCARD
static FILE* cfg_open( char const *cfg_path, cfg_opts opts ) {
  if ( cfg_path == NULL )
    return NULL;

  static char const FOPEN_FAILED[] = "fopen failed";

  FILE *const cfg_file = fopen( cfg_path, "r" );
  bool const  ok = cfg_file != NULL;
  static bool printed_configuration_header;

  if ( IS_VERBOSE( CFG_FILE_PATHS ) ) {
    // LCOV_EXCL_START: configuration paths are absolute
    if ( verbose_new_section( &printed_configuration_header ) )
      verbose_printf( "configuration files:\n" );
    verbose_printf(
      "  \"%s\": %s\n",
      cfg_path, ok ? "OK" : tidy_strerror( FOPEN_FAILED )
    );
    fflush( stdout );
    // LCOV_EXCL_STOP
  }

  if ( !ok ) {
    switch ( errno ) {
      case ENOENT:
        if ( (opts & CFG_OPT_IGNORE_ENOENT) != 0 )
          break;
        FALLTHROUGH;
      default:
        if ( (opts & CFG_OPT_ERROR_IS_FATAL) != 0 ) {
          print_file_error( cfg_path, 0, 0,
            "%s\n", tidy_strerror( FOPEN_FAILED )
          );
          exit( EX_NOINPUT );
        }
        print_file_warning( cfg_path, 0, 0,
          "%s\n", tidy_strerror( FOPEN_FAILED )
        );
        ++warning_count;
        break;
    } // switch
  }

  return cfg_file;
}

/**
 * Parses a configuration file.
 *
 * @param cfg_path The configurarion file path.
 * @param cfg_file The `FILE*` corresponding to \a cfg_path.
 * @param layer_id Current configuration file layer.
 */
static void cfg_parse( char const *cfg_path, FILE *cfg_file,
                       unsigned layer_id ) {
  assert( cfg_path != NULL );
  assert( cfg_file != NULL );

  toml_file toml;
  toml_file_init( &toml, cfg_file );

  toml_table table;
  toml_table_init( &table );

  while ( toml_table_next( &toml, &table ) ) {
    if ( table.key.name == NULL ) {
      print_file_error(
        cfg_path, toml.loc.line, 1,
        "required table header missing\n"
      );
      ++error_count;
      continue;
    }
    if ( toml_table_empty( &table ) ) {
      print_file_warning(
        cfg_path, table.key.loc.line, table.key.loc.col,
        "\"%s\": empty table\n", table.key.name
      );
      ++warning_count;
      continue;
    }

    bool const is_it_table = is_include_tidy_table( table.key.name );
    cfg_table_kind ok_table_kinds = is_it_table ? TABLE_TIDY : TABLE_NONE;

    toml_iterator it;
    toml_iterator_init( &it, &table );
    for ( toml_key_value const *kv;
          (kv = toml_iterator_next( &it )) != NULL; ) {
      cfg_key const *const found_key = cfg_key_find( kv->key.name );
      if ( found_key == NULL ) {
        print_file_error(
          cfg_path, kv->key.loc.line, kv->key.loc.col,
          "\"%s\": unknown key\n", kv->key.name
        );
        ++error_count;
        continue;
      }

      //
      // A key can be allowed in the include-tidy table and in others (e.g.,
      // "keep-includes"), so consider only the kinds relevant to this table.
      //
      cfg_table_kind const key_kinds = found_key->ok_table_kinds &
        (is_it_table ? TABLE_TIDY : ~TO_UNSIGNED_EXPR( TABLE_TIDY ));

      if ( ok_table_kinds == TABLE_NONE && key_kinds == TABLE_NONE ) {
        // This isn't the include-tidy table, yet this (first) key is allowed
        // only there.
        print_file_error(
          cfg_path, kv->key.loc.line, kv->key.loc.col,
          "\"%s\": key allowed only in %s table\n",
          found_key->name, TABLE_KINDS[ TABLE_TIDY ]
        );
        ++error_count;
        continue;
      }

      if ( key_kinds != TABLE_NONE &&
           (ok_table_kinds == TABLE_NONE ||
            is_0n_bit_only_in_set( key_kinds, ok_table_kinds )) ) {
        ok_table_kinds = key_kinds;
      }
      else if ( (key_kinds & ok_table_kinds) == 0 ) {
        cfg_table_kind const allowed =
          key_kinds != TABLE_NONE ? key_kinds : found_key->ok_table_kinds;
        assert( ok_table_kinds < ARRAY_SIZE( TABLE_KINDS ) );
        assert( allowed < ARRAY_SIZE( TABLE_KINDS ) );
        print_file_error(
          cfg_path, kv->key.loc.line, kv->key.loc.col,
          "\"%s\": key not allowed in %s table%s; allowed only in %s table%s\n",
          found_key->name,
          TABLE_KINDS[ ok_table_kinds ],
          is_1_bit( ok_table_kinds ) ? "" : "s",
          TABLE_KINDS[ allowed ],
          is_1_bit( allowed ) ? "" : "s"
        );
        ++error_count;
        continue;
      }

      cfg_parse_fn_args const cfg = {
        .cfg_path = cfg_path,
        .layer_id = layer_id,
        .table = &table,
        .key = &kv->key,
        .value = &kv->value
      };
      (*found_key->parse_fn)( &cfg );
    } // for
  } // while

  toml_table_cleanup( &table );

  if ( toml.error ) {
    print_file_error(
      cfg_path, toml.loc.line, toml.loc.col,
      "%s\n", toml_error_msg( &toml )
    );
    ++error_count;
  }

  toml_file_cleanup( &toml );

  if ( warning_count > 0 || error_count > 0 ) {
    EPRINTF( "%s: ", prog_name );
    if ( warning_count > 0 )
      EPRINTF( "%u warning%s", warning_count, plural_s( warning_count ) );
    if ( error_count > 0 ) {
      if ( warning_count > 0 )
        EPUTS( " and " );
      EPRINTF( "%u error%s", error_count, plural_s( error_count ) );
    }
    EPUTS( " generated\n" );
    if ( error_count > 0 )
      exit( EX_CONFIG );
  }
}

/**
 * Reads configuration files, if any.
 *
 * @return Returns whether any configuration file has been read.
 */
static bool cfg_read_files( void ) {
  typedef struct cfg_file cfg_file;

  struct cfg_file {
    FILE *file;                         ///< Configuration file.
    char *path;                         ///< Path of file.
  };

  cfg_file cfg_layer[ CFG_LAYER_MAX ];
  unsigned cfg_layer_count = 0;

  strbuf_t path_buf = STRBUF_INIT();
  do {
    FILE *const file = cfg_file_find( opt_config_path, &path_buf );
    if ( file == NULL )
      break;
    assert( cfg_layer_count < ARRAY_SIZE( cfg_layer ) );
    cfg_layer[ cfg_layer_count++ ] = (cfg_file){
      .file = file,
      .path = strbuf_take( &path_buf )
    };
  } while ( opt_config_layers );
  strbuf_cleanup( &path_buf );

  for ( unsigned layer_id = cfg_layer_count; layer_id-- > 0; ) {
    cfg_file *const layer = &cfg_layer[ layer_id ];
    cfg_parse( layer->path, layer->file, layer_id );
    fclose( layer->file );
    free( layer->path );
    warning_count = 0;
  } // for

  return cfg_layer_count > 0;
}

/**
 * Adds \a attr to \a rel_path, but only when the file being tidied is \a
 * scope_rel_path.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rel_path The relative path of the file to add \a attr to.
 * @param scope_rel_path The relative path of the scope to limit \a attr to.
 * @param attr The attribute to add.
 */
static void cfg_source_attr_add( cfg_parse_fn_args const *cfg,
                                 char const *rel_path,
                                 char const *scope_rel_path,
                                 cfg_source_attr attr ) {
  assert( cfg != NULL );
  assert( rel_path != NULL );
  assert( scope_rel_path != NULL );
  assert( attr != ATTR_NONE );

  cfg_source *const csrc =
    cfg_source_find_or_add( cfg, rel_path, /*pinserted=*/NULL );

  cfg_source_scope new_scope = {
    .rel_path = path_no_dot_slash( scope_rel_path ),
    .attr = attr,
    .log = { .layer_id = cfg->layer_id, .set_attr = attr }
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &csrc->scope_set, &new_scope, sizeof new_scope );
  cfg_source_scope *const scope = HT_DINT( hti.entry );

  if ( hti.inserted ) {
    scope->rel_path = strdup_or_exit( scope->rel_path );
  }
  else {
    cfg_source_attr_merge(
      cfg, rel_path, /*is_header=*/true, &scope->attr, attr, &scope->log
    );
  }
}

/**
 * Gets whether two cfg_source_attr values can be combined for the same file.
 *
 * @param i_sa The first cfg_source_attr.
 * @param j_sa The second cfg_source_attr.
 * @param is_header If `true`, the file is a header.
 * @return Returns `true` only if \a i_sa and \a j_sa can be combined.
 */
NODISCARD
static bool cfg_source_attr_combine( cfg_source_attr i_sa, cfg_source_attr j_sa,
                                     bool is_header ) {
  unsigned const combined_sa = i_sa | j_sa;
  if ( is_01_bit( combined_sa ) )
    return true;
  if ( (combined_sa & ATTR_HEADER_ELIDE) != ATTR_NONE )
    return false;                       // elide is exclusive
  // What remains is some combination of IGNORE, FIRST, and KEEP.
  return (combined_sa & ATTR_IGNORE) == 0 || is_header;
}

/**
 * Merges \a attr into \a *pdst_attr.
 *
 * @remarks Conflicts matter only within the same configuration file where the
 * first request wins: setting an attribute that the layer has already cleared,
 * or one that can't coexist with one it has already set, is an error; setting
 * one more than once is a warning.  Across configuration files, the current
 * (higher-priority) one wins; the lower-priority setting is discarded.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rel_path The relative path of the file being modified.
 * @param is_header If `true`, the file is a header.
 * @param pdst_attr A pointer to the attribute(s) to merge into.
 * @param attr The attribute to merge.
 * @param log A pointer to what the layer has done to \a *pdst_attr.  It's
 * updated only if the merge happens.
 */
static void cfg_source_attr_merge( cfg_parse_fn_args const *cfg,
                                   char const *rel_path, bool is_header,
                                   cfg_source_attr *pdst_attr,
                                   cfg_source_attr attr,
                                   cfg_source_log *log ) {
  assert( cfg != NULL );
  assert( rel_path != NULL );
  assert( pdst_attr != NULL );
  assert( log != NULL );

  cfg_source_log_roll( log, cfg->layer_id );

  if ( (log->cleared_attr & attr) != ATTR_NONE ) {
    print_file_error(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\" for \"%s\" conflicts with previous removal of \"%s\"\n",
      cfg->key->name, rel_path, cfg_source_attr_str( log->cleared_attr & attr )
    );
    ++error_count;
    return;
  }

  if ( !cfg_source_attr_combine( log->set_attr, attr, is_header ) ) {
    print_file_error(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\" for \"%s\" incompatible with previous \"%s\"\n",
      cfg->key->name, rel_path, cfg_source_attr_str( log->set_attr )
    );
    ++error_count;
    return;
  }

  if ( (log->set_attr & attr) == attr ) {
    print_file_warning(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\": \"%s\" specified more than once\n",
      cfg->key->name, rel_path
    );
    ++warning_count;
    return;
  }

  //
  // Across layers, the current (higher-priority) layer wins: keep the old
  // attributes only if they can coexist with the new one.
  //
  if ( cfg_source_attr_combine( *pdst_attr, attr, is_header ) )
    *pdst_attr |= attr;
  else
    *pdst_attr = attr;
  log->set_attr |= attr;
}

/**
 * Gets the string representation of \a attr.
 *
 * @param attr The cfg_source_attr to get the string for.
 * @return Returns said string.
 */
NODISCARD
static char const* cfg_source_attr_str( cfg_source_attr attr ) {
  switch ( STATIC_CAST( unsigned, attr ) ) {
    case ATTR_NONE:
      return "";
    case ATTR_IGNORE:
      return "+ignore";
    case ATTR_HEADER_ELIDE:
      return "+elide";
    case ATTR_HEADER_FIRST:
      return "+first";
    case ATTR_HEADER_KEEP:
      return "+keep";

    case ATTR_HEADER_FIRST | ATTR_HEADER_KEEP:
      return "+first +keep";

    case ATTR_IGNORE | ATTR_HEADER_FIRST:
      return "+ignore +first";
    case ATTR_IGNORE | ATTR_HEADER_KEEP:
      return "+ignore +keep";
    case ATTR_IGNORE | ATTR_HEADER_FIRST | ATTR_HEADER_KEEP:
      return "+ignore +first +keep";

    default:
      UNEXPECTED_INT_VALUE( attr );
  } // switch
}

/**
 * Cleans-up a cfg_source.
 *
 * @param csrc The cfg_source to clean-up.
 */
static void cfg_source_cleanup( cfg_source *csrc ) {
  if ( csrc != NULL ) {
    FREE( csrc->rel_path );
    FREE( csrc->assoc_rel_path );
    FREE( csrc->proxy_rel_path );
    ht_table_cleanup(
      &csrc->scope_set, POINTER_CAST( ht_free_fn_t, &cfg_source_scope_cleanup )
    );
  }
}

/**
 * Dumps \a csrc.
 *
 * @param csrc The cfg_source to dump.
 */
static void cfg_source_dump( cfg_source const *csrc ) {
  assert( csrc != NULL );

  typedef struct source_attr_map source_attr_map;
  struct source_attr_map {
    cfg_source_attr   attr;
    char const       *attr_str;
  };

  static source_attr_map const SOURCE_ATTR_MAP[] = {
    { ATTR_IGNORE,        "ignore"  },
    { ATTR_HEADER_ELIDE,  "elide"   },
    { ATTR_HEADER_FIRST,  "first"   },
    { ATTR_HEADER_KEEP,   "keep"    },
  };

  verbose_printf( "  \"%s\"", csrc->rel_path );

  FOREACH_ARRAY_ELEMENT( source_attr_map, map, SOURCE_ATTR_MAP ) {
    if ( (csrc->attr & map->attr) != ATTR_NONE )
      printf( " +%s", map->attr_str );
  } // for

  if ( csrc->assoc_rel_path != NULL )
    printf( " assoc = \"%s\"", csrc->assoc_rel_path );
  if ( csrc->proxy_rel_path != NULL )
    printf( " proxy = \"%s\"", csrc->proxy_rel_path );

  if ( csrc->scope_set.size > 0 ) {
    array_t scope_array = ARRAY_INIT( sizeof( cfg_source_scope ) );
    array_reserve( &scope_array, csrc->scope_set.size );

    ht_iterator_t it;
    ht_iterator_init( &it, &csrc->scope_set );
    for ( cfg_source_scope const *scope;
          (scope = ht_iterator_next( &it )) != NULL; ) {
      *(cfg_source_scope*)array_push_back( &scope_array ) = *scope;
    } // for

    array_qsort( &scope_array, POINTER_CAST( array_cmp_fn_t, &str_ptr_cmp ) );

    for ( size_t i = 0; i < scope_array.len; ++i ) {
      cfg_source_scope const *const scope = array_at_nc( &scope_array, i );
      printf(
        " path-attr \"%s\" = %s",
        scope->rel_path, cfg_source_attr_str( scope->attr )
      );
    } // for

    array_cleanup( &scope_array, /*free_fn=*/NULL );
  }

  putchar( '\n' );
}

/**
 * Finds the cfg_source for \a rel_path, adding a new, empty one if there isn't
 * one already.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rel_path The relative path to find or add.
 * @param pinserted If not NULL, set to `true` only if a new cfg_source was
 * added.
 * @return Returns the cfg_source for \a rel_path.
 */
NODISCARD
static cfg_source* cfg_source_find_or_add( cfg_parse_fn_args const *cfg,
                                           char const *rel_path,
                                           bool *pinserted ) {
  assert( cfg != NULL );
  assert( rel_path != NULL );

  cfg_source new_source = {
    .rel_path = path_no_dot_slash( rel_path ),
    .log = { .layer_id = cfg->layer_id }
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &cfg_source_set, &new_source, sizeof new_source );
  cfg_source *const csrc = HT_DINT( hti.entry );
  if ( hti.inserted ) {
    csrc->rel_path = strdup_or_exit( csrc->rel_path );
    ht_table_init(
      &csrc->scope_set, HT_DINT, 2.0, 4,
      // See comment for cfg_source_scope::rel_path.
      POINTER_CAST( ht_cmp_fn_t, &str_ptr_cmp ),
      POINTER_CAST( ht_hash_fn_t, &fnv1a_str_ptr )
    );
  }
  if ( pinserted != NULL )
    *pinserted = hti.inserted;
  return csrc;
}

/**
 * Gets whether \a csrc has no attributes, associated header, or proxy header.
 *
 * @param csrc The cfg_source to check.
 * @return Returns `true` only if \a csrc is empty.
 */
NODISCARD
static bool cfg_source_is_empty( cfg_source const *csrc ) {
  return  csrc->attr == ATTR_NONE &&
          csrc->assoc_rel_path == NULL && csrc->proxy_rel_path == NULL &&
          csrc->scope_set.size == 0;
}

/**
 * Cleans-up a cfg_source_scope.
 *
 * @param scope The cfg_source_scope to clean-up.  If NULL, does nothing.
 */
static void cfg_source_scope_cleanup( cfg_source_scope *scope ) {
  if ( scope != NULL )
    FREE( scope->rel_path );
}

/**
 * Adds or removes \a attr to the cfg_source having \a rel_path.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rel_path The relative path of the include file to use.
 * @param attr The attribute to add or remove.
 * @param is_add If `true`, add \a attr; if `false`, remove it.
 * @param as_header If `true`, treat \a rel_path as a header even if it doesn't
 * have an extension of `.h*`.
 */
static void cfg_source_set_attr( cfg_parse_fn_args const *cfg,
                                 char const *rel_path, cfg_source_attr attr,
                                 bool is_add, bool as_header ) {
  assert( cfg != NULL );
  assert( rel_path != NULL );
  assert( attr != ATTR_NONE );

  rel_path = path_no_dot_slash( rel_path );

  bool inserted;
  cfg_source *const csrc = cfg_source_find_or_add( cfg, rel_path, &inserted );
  cfg_source_log_roll( &csrc->log, cfg->layer_id );

  if ( !is_add ) {
    //
    // Even if there's nothing to remove (or this leaves the cfg_source empty),
    // the removal is recorded so that a contradictory request later in this
    // layer is detected.  Empty cfg_sources are deleted at the end of the
    // layer.
    //
    if ( (csrc->log.set_attr & attr) != ATTR_NONE ) {
      assert( cfg->value->type == TOML_BOOL );
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\" value \"false\" for \"%s\""
        " conflicts with previous setting of \"%s\"\n",
        cfg->key->name, rel_path,
        cfg_source_attr_str( csrc->log.set_attr & attr )
      );
      ++error_count;
      return;
    }
    csrc->attr &= ~attr;
    csrc->log.cleared_attr |= attr;
    return;
  }

  if ( inserted ) {
    csrc->attr = csrc->log.set_attr = attr;
    return;
  }

  bool is_header;
  if ( as_header ) {
    is_header = true;
  }
  else {
    char const *const ext = path_ext( rel_path );
    tidy_ext const *const text = ext_find( ext );
    is_header = ext == NULL || text->is_header;
  }

  cfg_source_attr_merge(
    cfg, rel_path, is_header, &csrc->attr, attr, &csrc->log
  );
}

/**
 * Dumps all source paths.
 */
static void cfg_source_set_dump( void ) {
  if ( cfg_source_set.size == 0 )
    return;

  array_t cfg_source_array = ARRAY_INIT( sizeof(cfg_source) );
  array_reserve( &cfg_source_array, cfg_source_set.size );

  ht_iterator_t it;
  ht_iterator_init( &it, &cfg_source_set );
  for ( cfg_source const *csrc; (csrc = ht_iterator_next( &it )) != NULL; ) {
    if ( !cfg_source_is_empty( csrc ) )
      *(cfg_source*)array_push_back( &cfg_source_array ) = *csrc;
  } // for

  if ( cfg_source_array.len == 0 )
    goto done;                          // LCOV_EXCL_LINE

  array_qsort(
    &cfg_source_array, POINTER_CAST( array_cmp_fn_t, &str_ptr_cmp )
  );

  verbose_new_section( /*printed_header=*/NULL );
  verbose_printf( "configuration source paths:\n" );
  for ( size_t i = 0; i < cfg_source_array.len; ++i ) {
    cfg_source const *const csrc = array_at_nc( &cfg_source_array, i );
    cfg_source_dump( csrc );
  } // for

done:
  array_cleanup( &cfg_source_array, /*free_fn=*/NULL );
}

/**
 * Cleans-up a cfg_symbol.
 *
 * @param csym The cfg_symbol to clean up.  If NULL, does nothing.
 */
static void cfg_symbol_cleanup( cfg_symbol *csym ) {
  if ( csym != NULL ) {
    FREE( csym->sym_name );
    array_cleanup( &csym->header_rel_paths, &free_pptr );
    ht_table_cleanup(
      &csym->scope_set,
      POINTER_CAST( ht_free_fn_t, &cfg_symbol_scope_cleanup )
    );
  }
}

/**
 * Dumps \a csym.
 *
 * @param csym The cfg_symbol to dump.
 */
static void cfg_symbol_dump( cfg_symbol const *csym ) {
  assert( csym != NULL );

  verbose_printf( "  \"%s\" ", csym->sym_name );

  if ( csym->is_ignored ) {
    puts( "+ignore" );
  }
  else {
    PUTS( "-> [ " );
    char const *sep = "";
    for ( size_t i = 0; i < csym->header_rel_paths.len; ++i ) {
      char const *const header_rel_path =
        *(char const**)array_at_nc( &csym->header_rel_paths, i );
      printf( "%s\"%s\"", sep, header_rel_path );
      sep = ", ";
    } // for
    puts( " ]" );
  }
}

/**
 * Finds or creates the cfg_symbol for \a sym_name in preparation for either
 * ignoring it or adding a header to it, resolving any conflict between the
 * two.
 *
 * @remarks Conflicts matter only within the same configuration file where the
 * first request wins and an error is printed. Ignoring a symbol that the file
 * has already added a header to, or un-ignored, or adding a header to one that
 * the file has already ignored.  Across files, the current (higher-priority)
 * one wins: the lower-priority setting is discarded.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param sym_name The name of the symbol.
 * @param is_ignoring If `true`, the caller is about to ignore the symbol; if
 * `false`, it's about to add a header to it.
 * @return Returns the cfg_symbol or NULL if the request conflicts with a
 * previous one in the same configuration file.
 */
static cfg_symbol* cfg_symbol_find_or_add( cfg_parse_fn_args const *cfg,
                                           char const *sym_name,
                                           bool is_ignoring ) {
  assert( cfg != NULL );
  assert( sym_name != NULL );

  bool inserted;
  cfg_symbol *const csym = cfg_symbol_insert( cfg, sym_name, &inserted );
  if ( inserted )
    return csym;

  if ( is_ignoring ) {
    if ( csym->log.has_headers ) {
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\": \"ignore\" conflicts with previous \"header\"\n", sym_name
      );
      ++error_count;
      return NULL;
    }
    if ( csym->log.unignored ) {
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\" for \"%s\" conflicts with previous removal of \"%s\"\n",
        cfg->key->name, sym_name, cfg_source_attr_str( ATTR_IGNORE )
      );
      ++error_count;
      return NULL;
    }
    // Any headers are from a lower-priority layer.
    if ( csym->header_rel_paths.len > 0 )
      array_clear( &csym->header_rel_paths, &free_pptr );
  }
  else {
    if ( csym->log.ignored || csym->log.has_scopes ) {
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\": \"header\" conflicts with previous \"ignore\"\n", sym_name
      );
      ++error_count;
      return NULL;
    }
    // Any ignoring is from a lower-priority layer.
    csym->is_ignored = false;
    ht_table_clear(
      &csym->scope_set,
      POINTER_CAST( ht_free_fn_t, &cfg_symbol_scope_cleanup )
    );
  }

  return csym;
}

/**
 * Adds \a header_rel_path to the list of headers that \a sym_name is declared
 * in.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param sym_name The name of the symbol.
 * @param header_rel_path The header file that supposedly declares it.
 */
static void cfg_symbol_header_add( cfg_parse_fn_args const *cfg,
                                   char const *sym_name,
                                   char const *header_rel_path ) {
  assert( cfg != NULL );
  assert( sym_name != NULL );
  assert( header_rel_path != NULL );

  cfg_symbol *const csym =
    cfg_symbol_find_or_add( cfg, sym_name, /*ignoring=*/false );
  if ( csym == NULL )
    return;

  csym->log.has_headers = true;

  for ( size_t i = 0; i < csym->header_rel_paths.len; ++i ) {
    char const *const rel_path =
      *(char const**)array_at_nc( &csym->header_rel_paths, i );
    if ( strcmp( header_rel_path, rel_path ) == 0 )
      return;                           // LCOV_EXCL_LINE
  } // for

  *(char**)array_push_back( &csym->header_rel_paths ) =
    strdup_or_exit( header_rel_path );
}

/**
 * Ignore (or not) \a sym_name.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param sym_name The name of the symbol to ignore.
 * @param ignore If `true`, ignore the symbol; if `false`, don't.
 */
static void cfg_symbol_ignore( cfg_parse_fn_args const *cfg,
                               char const *sym_name, bool ignore ) {
  assert( cfg != NULL );
  assert( sym_name != NULL );

  if ( !ignore ) {
    //
    // Even if there's nothing to un-ignore, the request is recorded so that a
    // conflicting setting later in this configuration file is detected.
    //
    bool inserted;
    cfg_symbol *const csym = cfg_symbol_insert( cfg, sym_name, &inserted );
    if ( csym->log.ignored || csym->log.has_scopes ) {
      assert( cfg->value->type == TOML_BOOL );
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\" value \"false\" for \"%s\""
        " conflicts with previous setting of \"%s\"\n",
        cfg->key->name, sym_name, cfg_source_attr_str( ATTR_IGNORE )
      );
      ++error_count;
      return;
    }
    csym->is_ignored = false;
    csym->log.unignored = true;
    // Any scopes are from a lower-priority layer.
    ht_table_clear(
      &csym->scope_set,
      POINTER_CAST( ht_free_fn_t, &cfg_symbol_scope_cleanup )
    );
    return;
  }

  cfg_symbol *const csym =
    cfg_symbol_find_or_add( cfg, sym_name, /*ignoring=*/true );
  if ( csym == NULL )
    return;

  if ( csym->log.ignored ) {
    print_file_warning(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\": already ignored\n", sym_name
    );
    ++warning_count;
    return;
  }

  csym->is_ignored = true;
  csym->log.ignored = true;
}

/**
 * Initializes a cfg_symbol.
 *
 * @param csym The cfg_symbol to initialize.
 * @param sym_name The symbol's name.
 * @param layer_id The current configuration file layer.
 */
static void cfg_symbol_init( cfg_symbol *csym, char const *sym_name,
                             unsigned layer_id ) {
  assert( csym != NULL );
  assert( sym_name != NULL );

  csym->sym_name = strdup_or_exit( sym_name );
  array_init( &csym->header_rel_paths, sizeof( char* ) );
  ht_table_init(
    &csym->scope_set, HT_DINT, 2.0, 4,
    // See comment for cfg_symbol_scope::rel_path.
    POINTER_CAST( ht_cmp_fn_t, &str_ptr_cmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str_ptr )
  );
  csym->log.layer_id = layer_id;
}

/**
 * Finds or creates the cfg_symbol for \a sym_name and starts its log over if
 * it's for a different layer.
 *
 * @note Unlike cfg_symbol_find_or_add(), it doesn't resolve any conflicts.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param sym_name The name of the symbol.
 * @param pinserted A pointer to receive `true` only if the cfg_symbol is new.
 * @return Returns the cfg_symbol.
 */
static cfg_symbol* cfg_symbol_insert( cfg_parse_fn_args const *cfg,
                                      char const *sym_name, bool *pinserted ) {
  assert( cfg != NULL );
  assert( sym_name != NULL );
  assert( pinserted != NULL );

  cfg_symbol new_csym = { .sym_name = sym_name };
  ht_insert_rv_t const hti =
    ht_table_insert( &cfg_symbol_set, &new_csym, sizeof new_csym );
  cfg_symbol *const csym = HT_DINT( hti.entry );
  *pinserted = hti.inserted;
  if ( hti.inserted )
    cfg_symbol_init( csym, sym_name, cfg->layer_id );
  else
    cfg_symbol_log_roll( &csym->log, cfg->layer_id );
  return csym;
}

/**
 * Gets whether \a csym is neither ignored nor has any headers, i.e.,
 * equivalent to there being no cfg_symbol at all.
 *
 * @param csym The cfg_symbol to check.
 * @return Returns `true` only if \a csym is empty.
 */
NODISCARD
static bool cfg_symbol_is_empty( cfg_symbol const *csym ) {
  return  !csym->is_ignored &&
          csym->header_rel_paths.len == 0 &&
          csym->scope_set.size == 0;
}

/**
 * Ignores \a sym_name only when tidying \a scope_rel_path.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param sym_name The name of the symbol to ignore.
 * @param scope_rel_path The relative path of the file to limit it to.
 */
static void cfg_symbol_scope_add( cfg_parse_fn_args const *cfg,
                                  char const *sym_name,
                                  char const *scope_rel_path ) {
  assert( cfg != NULL );
  assert( sym_name != NULL );
  assert( scope_rel_path != NULL );

  bool inserted;
  cfg_symbol *const csym = cfg_symbol_insert( cfg, sym_name, &inserted );
  if ( csym->log.unignored ) {
    print_file_error(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\" for \"%s\" conflicts with previous removal of \"%s\"\n",
      cfg->key->name, sym_name, cfg_source_attr_str( ATTR_IGNORE )
    );
    ++error_count;
    return;
  }
  if ( csym->log.has_headers ) {
    print_file_error(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\": \"ignore\" conflicts with previous \"header\"\n", sym_name
    );
    ++error_count;
    return;
  }
  csym->log.has_scopes = true;

  cfg_symbol_scope new_scope = {
    .rel_path = path_no_dot_slash( scope_rel_path ),
    .layer_id = cfg->layer_id
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &csym->scope_set, &new_scope, sizeof new_scope );
  cfg_symbol_scope *const scope = HT_DINT( hti.entry );

  if ( hti.inserted ) {
    scope->rel_path = strdup_or_exit( scope->rel_path );
    return;
  }

  if ( scope->layer_id == cfg->layer_id ) {
    print_file_warning(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\": already ignored\n", sym_name
    );
    ++warning_count;
  }

  scope->layer_id = cfg->layer_id;
}

/**
 * Cleans-up a cfg_symbol_scope.
 *
 * @param scope The cfg_symbol_scope to clean-up.  If NULL, does nothing.
 */
static void cfg_symbol_scope_cleanup( cfg_symbol_scope *scope ) {
  if ( scope != NULL )
    FREE( scope->rel_path );
}

/**
 * Dumps all symbol includes.
 */
static void cfg_symbol_set_dump( void ) {
  if ( cfg_symbol_set.size == 0 )
    return;

  array_t cfg_symbol_array = ARRAY_INIT( sizeof(cfg_symbol) );
  array_reserve( &cfg_symbol_array, cfg_symbol_set.size );

  ht_iterator_t it;
  ht_iterator_init( &it, &cfg_symbol_set );
  for ( cfg_symbol const *csym; (csym = ht_iterator_next( &it )) != NULL; ) {
    if ( !cfg_symbol_is_empty( csym ) )
      *(cfg_symbol*)array_push_back( &cfg_symbol_array ) = *csym;
  } // for

  if ( cfg_symbol_array.len == 0 ) {
    // LCOV_EXCL_START
    array_cleanup( &cfg_symbol_array, /*free_fn=*/NULL );
    return;
    // LCOV_EXCL_STOP
  }

  array_qsort(
    &cfg_symbol_array, POINTER_CAST( array_cmp_fn_t, &str_ptr_cmp )
  );

  verbose_new_section( /*printed_header=*/NULL );
  verbose_printf( "configuration symbols:\n" );
  for ( size_t i = 0; i < cfg_symbol_array.len; ++i ) {
    cfg_symbol const *const csym = array_at_nc( &cfg_symbol_array, i );
    cfg_symbol_dump( csym );
  } // for

  array_cleanup( &cfg_symbol_array, /*free_fn=*/NULL );
}

/**
 * Gets the full path of the user's home directory.
 *
 * @return Returns said directory or NULL if it is not obtainable.
 */
NODISCARD
static char const* home_dir( void ) {
  static char const *home;

  RUN_ONCE {
    if ( (opt_test & TIDY_TEST_NO_HOME) == TIDY_TEST_NONE ) {
      home = null_if_empty( getenv( "HOME" ) );
#if HAVE_GETEUID && HAVE_GETPWUID && HAVE_STRUCT_PASSWD_PW_DIR
      if ( home == NULL ) {
        // LCOV_EXCL_START
        struct passwd const *const pw = getpwuid( geteuid() );
        if ( pw != NULL )
          home = null_if_empty( pw->pw_dir );
        // LCOV_EXCL_STOP
      }
#endif /* HAVE_GETEUID && && HAVE_GETPWUID && HAVE_STRUCT_PASSWD_PW_DIR */
    }
  }

  return home;
}

/**
 * Parses a single string value of an `"elide-includes"` or `"keep-includes"`
 * key.
 *
 * @remarks
 * In the `include-tidy` table, \a attr applies to the include in all files.
 * In any other table, it applies only when the file being tidied is the one
 * that the table names.  Both keys share this so that conflicts between them
 * (e.g., eliding and keeping the same include) are detected.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param attr The attribute to apply to the include.
 */
static void include_attr_parse_string( cfg_parse_fn_args const *cfg,
                                       cfg_source_attr attr ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  if ( is_include_tidy_table( cfg->table->key.name ) ) {
    cfg_source_set_attr(
      cfg, cfg->value->s, attr, /*is_add=*/true, /*as_header=*/true
    );
  }
  else {
    cfg_source_attr_add( cfg, cfg->value->s, cfg->table->key.name, attr );
  }
}

/**
 * Gets whether \a rel_path is among \a includes.
 *
 * @param rel_path The relative path of an include file, e.g., `"stdio.h"` or
 * `"sys/wait.h"`.
 * @param includes An array of include paths.
 * @return Returns `true` only if \a rel_path is among \a includes.
 */
NODISCARD
static bool is_standard_include( char const *rel_path,
                                 array_t const *includes ) {
  assert( rel_path != NULL );
  assert( path_is_relative( rel_path ) );
  assert( includes != NULL );

  for ( size_t i = 0; i < includes->len; ++i ) {
    char const *const pattern = *(char const**)array_at_nc( includes, i );
    int const flags = strstr( pattern, "**" ) == NULL ? FNM_PATHNAME : 0;
    int const fnm_rv = fnmatch( pattern, rel_path, flags );
    switch ( fnm_rv ) {
      case 0:
        return true;
      case FNM_NOMATCH:
      default:
        // The man page for fnmatch(3) says it can return another non-zero
        // value on error -- but it's implementation specific, so just treat it
        // the same as FNM_NOMATCH.
        break;
    } // switch
  } // for

  return false;
}

/**
 * Gets whether \a path is a header file.
 *
 * @param path The path to check.
 * @return Returns `true` if either \a path has no extension or its extension
 * is of a header file.
 *
 * @sa path_is_source_file()
 */
static bool path_is_header_file( char const *path ) {
  char const *const ext = path_ext( path );
  if ( ext == NULL )
    return true;
  tidy_ext const *const text = ext_find( ext );
  return text != NULL && text->is_header;
}

/**
 * Gets whether \a path is a source (non-header) file.
 *
 * @param path The path to check.
 * @return Returns `true` only if \a path's extension is of a source file.
 *
 * @sa path_is_header_file()
 */
static bool path_is_source_file( char const *path ) {
  char const *const ext = path_ext( path );
  if ( ext == NULL )
    return false;
  tidy_ext const *const text = ext_find( ext );
  return text != NULL && !text->is_header;
}

/**
 * Prints an error message saying that \a value is invalid.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param value The toml_value to use.  If NULL, then \a cfg's \ref
 * cfg_parse_fn_args::value "value" is used instead.
 * @param expected The expected type.  If not equal to \a value's type, then
 * <tt>&quot;; expected </tt><i>type</i><tt>&quot;</tt> is printed followed by
 * a newline; otherwise no newline is printed.
 *
 * @note \ref error_count is incremented.
 */
static void print_invalid_value( cfg_parse_fn_args const *cfg,
                                 toml_value const *value, toml_type expected ) {
  assert( cfg != NULL );
  if ( value == NULL )
    value = cfg->value;

  print_file_error( cfg->cfg_path, value->loc.line, value->loc.col, "" );
  toml_value_print( value, stderr );
  EPRINTF( ": invalid value for \"%s\"", cfg->key->name );
  if ( value->type != expected )
    EPRINTF( "; expected %s\n", toml_type_name( expected ) );

  ++error_count;
}

// LCOV_EXCL_START
/**
 * Prints statistics.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "configuration source set:\n" );
  verbose_statf( vsc,
    "csrc-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cfg_source_set )
  );
  verbose_statf( vsc, "csrc-size = %u\n", cfg_source_set.size );

  verbose_statf( vsc, "configuration symbol set:\n" );
  verbose_statf( vsc,
    "csym-load-factor = " TIDY_STAT_LF_FMT "\n",
     ht_table_load_factor( &cfg_symbol_set )
  );
  verbose_statf( vsc, "csym-size = %u\n", cfg_symbol_set.size );
}
// LCOV_EXCL_STOP

/**
 * Prints a TOML value.
 *
 * @param value The toml_value to print.
 * @param fout The `FILE` to print to.
 */
static void toml_value_print( toml_value const *value, FILE *fout ) {
  assert( value != NULL );

  switch ( value->type ) {
    case TOML_BOOL:
      fprintf( fout, "\"%s\"", value->b ? "true" : "false" );
      break;
    case TOML_INT:
      fprintf( fout, "\"%ld\"", value->i );
      break;
    case TOML_STRING:
      fprintf( fout, "\"%s\"", value->s );
      break;
    case TOML_ARRAY:
      fputs( "array", fout );
      break;
  } // switch
}

////////// local configutation key parsing functions //////////////////////////

/**
 * Parses the value of an `"add-c-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa add_cxx_includes_parse()
 */
static void add_c_includes_parse( cfg_parse_fn_args const *cfg ) {
  array_t add_c_includes;
  if ( !toml_string_array_parse( cfg, &add_c_includes ) )
    return;
  array_push_array_back( &std_c_includes, &add_c_includes );
  array_cleanup( &add_c_includes, /*free_fn=*/NULL );
}

/**
 * Parses the value of an `"add-cxx-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa add_c_includes_parse()
 */
static void add_cxx_includes_parse( cfg_parse_fn_args const *cfg ) {
  array_t add_cxx_includes;
  if ( !toml_string_array_parse( cfg, &add_cxx_includes ) )
    return;
  array_push_array_back( &std_cxx_includes, &add_cxx_includes );
  array_cleanup( &add_cxx_includes, /*free_fn=*/NULL );
}

/**
 * Parses the value of an `"align-column"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void align_column_parse( cfg_parse_fn_args const *cfg ) {
  long int_value;
  if ( !toml_int_parse( cfg, 0, OPT_ALIGN_COLUMN_MAX, &int_value ) )
    return;
  if ( !option_is_set( COPT(ALIGN_COLUMN) ) ) {
    opt_align_column = STATIC_CAST( unsigned, int_value );
    option_mark_set( COPT(ALIGN_COLUMN) );
  }
}

/**
 * Parses the value of an `"all-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void all_includes_parse( cfg_parse_fn_args const *cfg ) {
  bool all_includes;
  if ( !toml_bool_parse( cfg, &all_includes ) )
    return;
  if ( !option_is_set( COPT(ALL_INCLUDES) ) ) {
    opt_all_includes = all_includes;
    option_mark_set( COPT(ALL_INCLUDES) );
  }
}

/**
 * Parses the value of an `"associated-header"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void associated_header_parse( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );

  if ( !path_is_source_file( cfg->table->key.name ) ) {
    print_file_error(
      cfg->cfg_path, cfg->key->loc.line, cfg->key->loc.col,
      "\"%s\": only non-header files may have an associated header\n",
      cfg->table->key.name
    );
    ++error_count;
    return;
  }

  char const *assoc_rel_path;
  if ( !toml_string_parse( cfg, &assoc_rel_path ) )
    return;

  cfg_source *const csrc =
    cfg_source_find_or_add( cfg, cfg->table->key.name, /*pinserted=*/NULL );

  //
  // A cfg_source can have either an associated header or a proxy, but not
  // both.  Only a source file can have an associated header (checked above)
  // and only a header file can be proxied (see proxy_includes_parse_string()).
  //
  assert( csrc->proxy_rel_path == NULL );

  assoc_rel_path = path_no_dot_slash( assoc_rel_path );
  FREE( csrc->assoc_rel_path );
  csrc->assoc_rel_path = strdup_or_exit( assoc_rel_path );
}

/**
 * Parses the value of an `"color"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void color_parse( cfg_parse_fn_args const *cfg ) {
  char const *string_value;
  if ( !toml_string_parse( cfg, &string_value ) )
    return;
  if ( option_is_set( COPT(COLOR) ) )
    return;                             // LCOV_EXCL_LINE
  if ( !opt_color_parse( string_value ) ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    EPUTS(
      "; must be one of "
      "\"always\", \"auto\", \"isatty\", \"never\", "
      "\"not_file\", \"not_isreg\", or \"tty\"\n"
    );
    return;
  }
  option_mark_set( COPT(COLOR) );
}

/**
 * Parses the value of an `"comment-style"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void comment_style_parse( cfg_parse_fn_args const *cfg ) {
  char const *string_value;
  if ( !toml_string_parse( cfg, &string_value ) )
    return;
  if ( option_is_set( COPT(COMMENT_STYLE) ) )
    return;                             // LCOV_EXCL_LINE
  if ( !opt_comment_style_parse( string_value ) ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    EPUTS( "; must be one of \"//\", \"/*\", or \"none\"\n" );
    return;
  }
  option_mark_set( COPT(COMMENT_STYLE) );
  opt_all_includes = true;
  option_mark_set( COPT(ALL_INCLUDES) );
}

/**
 * Parses the value of an `"comment-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void comment_symbols_parse( cfg_parse_fn_args const *cfg ) {
  char const *string_value;
  if ( !toml_string_parse( cfg, &string_value ) )
    return;
  if ( option_is_set( COPT(COMMENT_SYMBOLS) ) )
    return;                             // LCOV_EXCL_LINE
  if ( !opt_comment_symbols_parse( string_value ) ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    EPUTS(
      "; must be one of "
      "\"alpha\", \"length\", \"ref-count\", or \"most-used\"\n"
    );
    return;
  }
  option_mark_set( COPT(COMMENT_SYMBOLS) );
  opt_all_includes = true;
  option_mark_set( COPT(ALL_INCLUDES) );
}

/**
 * Parses the value of a `"declares-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa declares_symbols_parse_string()
 */
static void declares_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &declares_symbols_parse_string );
}

/**
 * Parses a single string value of a `"declares-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa declares_symbols_parse()
 * @sa declaring_includes_parse_string()
 */
static void declares_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );
  cfg_symbol_header_add(
    cfg, cfg->value->s, path_no_dot_slash( cfg->table->key.name )
  );
}

/**
 * Parses the value of an `"declaring-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa declaring_includes_parse_string()
 */
static void declaring_includes_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &declaring_includes_parse_string );
}

/**
 * Parses a single string value of an `"declaring-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa declaring_includes_parse()
 * @sa declares_symbols_parse_string()
 */
static void declaring_includes_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );
  cfg_symbol_header_add(
    cfg, cfg->table->key.name, path_no_dot_slash( cfg->value->s )
  );
}

/**
 * Parses the value of an `"elide-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa elide_include_parse_string()
 */
static void elide_includes_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &elide_include_parse_string );
}

/**
 * Parses a single string value of an `"elide-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa elide_includes_parse()
 */
static void elide_include_parse_string( cfg_parse_fn_args const *cfg ) {
  include_attr_parse_string( cfg, ATTR_HEADER_ELIDE );
}

/**
 * Parses the value of a `"error"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void error_parse( cfg_parse_fn_args const *cfg ) {
  char const *string_value;
  if ( !toml_string_parse( cfg, &string_value ) )
    return;
  if ( option_is_set( COPT(ERROR) ) )
    return;                             // LCOV_EXCL_LINE
  if ( !opt_error_parse( string_value ) ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    EPUTS( "; must be one of \"always\", \"never\", or \"violations\"\n" );
  }
  option_mark_set( COPT(ERROR) );
}

/**
 * Parses the value of an `"first-include"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void first_include_parse( cfg_parse_fn_args const *cfg ) {
  bool is_first;
  if ( toml_bool_parse( cfg, &is_first ) ) {
    cfg_source_set_attr(
      cfg, cfg->table->key.name, ATTR_HEADER_FIRST, is_first, /*as_header=*/true
    );
  }
}

/**
 * Parses the value of an `"ignore-path"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_path_parse( cfg_parse_fn_args const *cfg ) {
  bool is_ignore;
  if ( toml_bool_parse( cfg, &is_ignore ) ) {
    cfg_source_set_attr(
      cfg, cfg->table->key.name, ATTR_IGNORE, is_ignore, /*as_header=*/false
    );
  }
}

/**
 * Parses the value of an `"ignore-paths"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_paths_parse_string()
 */
static void ignore_paths_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &ignore_paths_parse_string );
}

/**
 * Parses a single string value of an `"ignore-paths"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_paths_parse()
 */
static void ignore_paths_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );
  cfg_source_set_attr(
    cfg, cfg->value->s, ATTR_IGNORE, /*add=*/true, /*as_header=*/false
  );
}

/**
 * Parses the value of an `"ignore-symbol"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_symbol_parse( cfg_parse_fn_args const *cfg ) {
  bool is_ignore;
  if ( toml_bool_parse( cfg, &is_ignore ) )
    cfg_symbol_ignore( cfg, cfg->table->key.name, is_ignore );
}

/**
 * Parses the value of an `"ignore-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_symbols_parse_string()
 */
static void ignore_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &ignore_symbols_parse_string );
}

/**
 * Parses a single string value of an `"ignore-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_symbols_parse()
 */
static void ignore_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  if ( is_include_tidy_table( cfg->table->key.name ) )
    cfg_symbol_ignore( cfg, cfg->value->s, /*ignore=*/true );
  else
    cfg_symbol_scope_add( cfg, cfg->value->s, cfg->table->key.name );
}

/**
 * Parses the value of a `"keep-include"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void keep_include_parse( cfg_parse_fn_args const *cfg ) {
  bool keep;
  if ( toml_bool_parse( cfg, &keep ) ) {
    cfg_source_set_attr(
      cfg, cfg->table->key.name, ATTR_HEADER_KEEP, keep, /*as_header=*/true
    );
  }
}

/**
 * Parses the value of an `"keep-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa keep_includes_parse_string()
 */
static void keep_includes_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &keep_includes_parse_string );
}

/**
 * Parses a single string value of a `"keep-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa keep_includes_parse()
 */
static void keep_includes_parse_string( cfg_parse_fn_args const *cfg ) {
  include_attr_parse_string( cfg, ATTR_HEADER_KEEP );
}

/**
 * Parses the value of a `"line-length"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void line_length_parse( cfg_parse_fn_args const *cfg ) {
  long int_value;
  if ( !toml_int_parse( cfg, 0, OPT_LINE_LENGTH_MAX, &int_value ) )
    return;
  if ( !option_is_set( COPT(LINE_LENGTH) ) ) {
    opt_line_length = STATIC_CAST( unsigned, int_value );
    option_mark_set( COPT(LINE_LENGTH) );
  }
}

/**
 * Parses the value of a `"proxy-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void proxy_includes_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &proxy_includes_parse_string );
}

/**
 * Parses a single string value of a `"proxy-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void proxy_includes_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  if ( !path_is_header_file( cfg->table->key.name ) ) {
    print_file_error(
      cfg->cfg_path, cfg->key->loc.line, cfg->key->loc.col,
      "\"%s\": only header files may be a proxy\n",
      cfg->table->key.name
    );
    ++error_count;
    return;
  }

  if ( !path_is_header_file( cfg->value->s ) ) {
    //
    // The proxied path must also be a header.  This is what prevents a non-
    // header (that may have an associated header) from having a proxy.
    //
    print_file_error(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\": only header files may be proxied\n", cfg->value->s
    );
    ++error_count;
    return;
  }

  cfg_source *const csrc =
    cfg_source_find_or_add( cfg, cfg->value->s, /*pinserted=*/NULL );

  //
  // A cfg_source can have either an associated header or a proxy, but not
  // both.  Only a header file can be proxied (checked above) and only a source
  // file can have an associated header (see associated_header_parse()).
  //
  assert( csrc->assoc_rel_path == NULL );

  if ( csrc->proxy_rel_path != NULL ) {
    if ( csrc->proxy_layer_id == cfg->layer_id ) {
      print_file_warning(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\": already proxied by \"%s\"\n",
        cfg->value->s, csrc->proxy_rel_path
      );
      ++warning_count;
      return;
    }
    FREE( csrc->proxy_rel_path );       // higher-priority layer wins
  }

  char const *const proxy_rel_path = path_no_dot_slash( cfg->table->key.name );
  csrc->proxy_rel_path = strdup_or_exit( proxy_rel_path );
  csrc->proxy_layer_id = cfg->layer_id;
}

/**
 * Parses the value of an `"std-c-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void std_c_includes_parse( cfg_parse_fn_args const *cfg ) {
  if ( std_c_includes.len == 0 )
    PJL_DISCARD_RV( toml_string_array_parse( cfg, &std_c_includes ) );
}

/**
 * Parses the value of an `"std-cxx-includes"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void std_cxx_includes_parse( cfg_parse_fn_args const *cfg ) {
  if ( std_cxx_includes.len == 0 )
    PJL_DISCARD_RV( toml_string_array_parse( cfg, &std_cxx_includes ) );
}

/**
 * Dumps the array of standard includes.
 *
 * @param lang_name The name for the language whose includes to dump.
 * @param std_includes The array of includes to dump.
 */
static void std_includes_dump( char const *lang_name,
                               array_t const *std_includes ) {
  assert( std_includes != NULL );

  if ( std_includes->len == 0 )
    return;

  array_t includes_copy = ARRAY_INIT( sizeof(char*) );
  array_reserve( &includes_copy, std_includes->len );
  for ( unsigned i = 0; i < std_includes->len; ++i ) {
    char const *const path = *(char const**)array_at_nc( std_includes, i );
    *(char const**)array_push_back( &includes_copy ) = path;
  } // for

  array_qsort( &includes_copy, POINTER_CAST( array_cmp_fn_t, &str_ptr_cmp ) );

  verbose_new_section( /*printed_header=*/NULL );
  verbose_printf( "standard %s headers:\n", lang_name );
  for ( unsigned i = 0; i < includes_copy.len; ++i ) {
    char const *const path = *(char const**)array_at_nc( &includes_copy, i );
    verbose_printf( "  <%s>\n", path );
  } // for

  array_cleanup( &includes_copy, /*free_fn=*/NULL );
}

////////// extern functions ///////////////////////////////////////////////////

char const* cfg_header_get_proxy( char const *rel_path ) {
  assert( rel_path != NULL );

  cfg_source const find_source = { .rel_path = rel_path };
  ht_entry_t const *const entry =
    ht_table_find( &cfg_source_set, &find_source );
  if ( entry == NULL )
    return NULL;
  cfg_source const *const found_source = HT_DINT( entry );
  return found_source->proxy_rel_path;
}

void cfg_include_set_attr( tidy_include *include ) {
  assert( include != NULL );

  cfg_source const find_source = { .rel_path = include->rel_path };
  ht_entry_t const *entry =
    ht_table_find( &cfg_source_set, &find_source );
  if ( entry == NULL )
    return;
  cfg_source const *const found_source = HT_DINT( entry );
  cfg_source_attr attr = found_source->attr;

  //
  // If the file being tidied has a scope for this include, its attribute
  // applies too (replacing the global one only if they can't coexist).
  //
  if ( found_source->scope_set.size > 0 ) {
    cfg_source_scope const find_scope = { .rel_path = include->source->path };
    entry = ht_table_find( &found_source->scope_set, &find_scope );
    if ( entry != NULL ) {
      cfg_source_scope const *const scope = HT_DINT( entry );
      attr = cfg_source_attr_combine( attr, scope->attr, /*is_header=*/true ) ?
        (attr | scope->attr) : scope->attr;
    }
  }

  //
  // Test bits rather than switch on the value since several can be set (ELIDE
  // and KEEP never are).  ATTR_IGNORE is handled by cfg_path_is_ignored().
  //
  if ( (attr & ATTR_HEADER_FIRST) != ATTR_NONE )
    include->sort_rank = TIDY_SORT_FIRST;
  if ( (attr & ATTR_HEADER_ELIDE) != ATTR_NONE )
    include->handling = TIDY_HANDLE_ELIDE;
  if ( (attr & ATTR_HEADER_KEEP) != ATTR_NONE )
    include->handling = TIDY_HANDLE_KEEP;
}

void cfg_init( void ) {
  ASSERT_RUN_ONCE();

  ht_table_init(
    &cfg_symbol_set, HT_DINT, 2.0, 64,
    // See comment for cfg_symbol::sym_name.
    POINTER_CAST( ht_cmp_fn_t, &str_ptr_cmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str_ptr )
  );
  ht_table_init(
    &cfg_source_set, HT_DINT, 2.0, 10,
    // See comment for cfg_source::rel_path.
    POINTER_CAST( ht_cmp_fn_t, &str_ptr_cmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str_ptr )
  );
  ATEXIT( &cfg_cleanup );

  if ( !cfg_read_files() ) {
    print_error( "no configuration file found\n" );
    exit( EX_CONFIG );
  }

  if ( IS_VERBOSE( CFG_SETTINGS ) ) {
    // LCOV_EXCL_START
    std_includes_dump( "C", &std_c_includes );
    std_includes_dump( "C++", &std_cxx_includes );
    cfg_symbol_set_dump();
    cfg_source_set_dump();
    fflush( stdout );
    // LCOV_EXCL_STOP
  }
}

bool cfg_is_standard_include( char const *rel_path, enum CXLanguageKind lang ) {
  assert( rel_path != NULL );
  assert( path_is_relative( rel_path ) );

  return  (lang == CXLanguage_CPlusPlus &&
           is_standard_include( rel_path, &std_cxx_includes )) ||
          is_standard_include( rel_path, &std_c_includes );
}

CXFile cfg_symbol_get_include( tidy_source const *source,
                               char const *sym_name ) {
  assert( source != NULL );
  assert( sym_name != NULL );

  cfg_symbol const find_csym = { .sym_name = sym_name };
  ht_entry_t const *const entry = ht_table_find( &cfg_symbol_set, &find_csym );
  if ( entry == NULL )
    return NULL;
  cfg_symbol const *const found_csym = HT_DINT( entry );

  tidy_include const *best_include = NULL;

  for ( size_t i = 0; i < found_csym->header_rel_paths.len; ++i ) {
    char const *const rel_path =
      *(char const**)array_at_nc( &found_csym->header_rel_paths, i );

    tidy_include *include = include_find_or_add_by_rel_path( source, rel_path );
    if ( include == NULL )
      continue;                         // LCOV_EXCL_LINE
    include = include_get_proxy( include );

    if ( best_include == NULL || include->depth < best_include->depth ) {
      best_include = include;
      if ( best_include->depth == 0 )
        break;
    }
  } // for

  return best_include != NULL ? best_include->file : NULL;
}

bool cfg_path_is_ignored( char const *path, char const **passoc_rel_path ) {
  assert( path != NULL );
  cfg_source const find_source = { .rel_path = path };
  ht_entry_t const *const entry =
    ht_table_find( &cfg_source_set, &find_source );
  if ( entry == NULL )
    return false;
  cfg_source const *const found_source = HT_DINT( entry );
  bool const is_ignored = (found_source->attr & ATTR_IGNORE) != ATTR_NONE;
  if ( !is_ignored )
    *passoc_rel_path = found_source->assoc_rel_path;
  return is_ignored;
}

bool cfg_symbol_is_ignored( char const *sym_name,
                            char const *source_rel_path ) {
  assert( sym_name != NULL );
  assert( source_rel_path != NULL );

  cfg_symbol const find_csym = { .sym_name = sym_name };
  ht_entry_t const *entry = ht_table_find( &cfg_symbol_set, &find_csym );
  if ( entry == NULL )
    return false;
  cfg_symbol const *const found_csym = HT_DINT( entry );
  if ( found_csym->is_ignored )
    return true;
  cfg_symbol_scope const find_scope = { .rel_path = source_rel_path };
  entry = ht_table_find( &found_csym->scope_set, &find_scope );
  return entry != NULL;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
