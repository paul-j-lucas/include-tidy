/*
**      include-tidy -- #include tidier
**      src/cli_options.c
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
 * Defines macros and functions for command-line options.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "cli_options.h"
#include "array.h"
#include "cli_util.h"
#include "ext.h"
#include "include-tidy.h"
#include "ipath.h"
#include "options.h"
#include "path_util.h"
#include "print.h"
#include "source.h"
#include "str_util.h"
#include "strbuf.h"
#include "test_util.h"
#include "util.h"
#include "verbose.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <ctype.h>                      /* for isalnum(), isprint() */
#include <errno.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>                     /* for exit() */
#include <string.h>                     /* for str...() */
#include <sys/wait.h>
#include <sysexits.h>
#include <unistd.h>                     /* for chdir(2) */

/// @endcond

/**
 * @addtogroup cli-options-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

/**
 * When given the `-v` (verbose) option, both `clang` and `gcc` emit this line
 * followed by a list of default system include search paths.
 *
 * @sa argv_add_include_paths()
 * @sa #COMPILER_SEARCH_END
 */
#define COMPILER_SEARCH_START  "#include <...> search starts here:"

/**
 * When given the `-v` (verbose) option, both `clang` and `gcc` emit this line
 * following a list of default system include search paths.
 *
 * @sa argv_add_include_paths()
 * @sa #COMPILER_SEARCH_START
 */
#define COMPILER_SEARCH_END    "End of search list."

////////// local constants ////////////////////////////////////////////////////

/**
 * Shared partial error message for an invalid `-Xtidy` option.
 */
static char const INVALID_XTIDY_OPTION[] =
  "invalid -Xtidy option; use --help or -h for help";

/**
 * Command-line options.
 *
 * @sa OPTIONS_HELP
 */
static struct option const OPTIONS[] = {
  { "align-column",     required_argument,  NULL, COPT(ALIGN_COLUMN)      },
  { "all-includes",     no_argument,        NULL, COPT(ALL_INCLUDES)      },
  { "color",            required_argument,  NULL, COPT(COLOR)             },
  { "comment-style",    required_argument,  NULL, COPT(COMMENT_STYLE)     },
  { "comment-symbols",  required_argument,  NULL, COPT(COMMENT_SYMBOLS)   },
  { "compiler",         required_argument,  NULL, COPT(COMPILER)          },
  { "config",           required_argument,  NULL, COPT(CONFIG)            },
  { "debug",            no_argument,        NULL, COPT(DEBUG)             },
  { "directory",        required_argument,  NULL, COPT(DIRECTORY)         },
  { "dry-run",          no_argument,        NULL, COPT(DRY_RUN)           },
  { "error",            required_argument,  NULL, COPT(ERROR)             },
  { "files",            required_argument,  NULL, COPT(FILES)             },
  { "help",             no_argument,        NULL, COPT(HELP)              },
  { "line-length",      required_argument,  NULL, COPT(LINE_LENGTH)       },
  { "no-config-layers", no_argument,        NULL, COPT(NO_CONFIG_LAYERS)  },
  { "verbose",          required_argument,  NULL, COPT(VERBOSE)           },
  { "version",          no_argument,        NULL, COPT(VERSION)           },
  { NULL,               0,                  NULL, 0                       }
};

/**
 * Command-line options help.
 *
 * @note It is indexed by short option characters.
 *
 * @sa cli_option_help()
 * @sa OPTIONS
 */
static char const *const OPTIONS_HELP[] = {
  [ COPT(ALIGN_COLUMN) ] = "Align comments to this column; default=" STRINGIFY(OPT_ALIGN_COLUMN_DEFAULT),
  [ COPT(ALL_INCLUDES) ] = "Print all includes, not just those in violation",
  [ COPT(COLOR) ] = "When to colorize output; default=\"not_file\"",
  [ COPT(COMMENT_STYLE) ] = "Comment style: \"//\", \"/*\", or \"none\"; default=\"//\"",
  [ COPT(COMMENT_SYMBOLS) ] = "Comment symbols sort order",
  [ COPT(COMPILER) ] = "Path of compiler to use or \"none\"; default=\"" OPT_COMPILER_DEFAULT "\"",
  [ COPT(CONFIG) ] = "Configuration file path",
  [ COPT(DEBUG) ] = "Print " PACKAGE " debug output",
  [ COPT(DIRECTORY) ] = "Change directory before tidying",
  [ COPT(DRY_RUN) ] = "Suppress parsing source files",
  [ COPT(ERROR) ] = "When to exit with a non-zero status",
  [ COPT(FILES) ] = "Read file paths from path or '-' for stdin",
  [ COPT(HELP) ] = "Print this help and exit",
  [ COPT(LINE_LENGTH) ] = "Line length; default=" STRINGIFY(OPT_LINE_LENGTH_DEFAULT),
  [ COPT(NO_CONFIG_LAYERS) ] = "Don't do configuration file layering",
  [ COPT(VERBOSE) ] = "Print verbose output",
  [ COPT(VERSION) ] = "Print version and exit",
};

////////// local variables ////////////////////////////////////////////////////

/**
 * @anchor ptu_argv_global
 * Each array is a list of command-line arguments that will eventually be
 * passed to `clang_parseTranslationUnit2` where:
 *
 *  + `[0]` is for C source files.
 *  + `[1]` is for C++ source files.
 *
 * @remarks Each lannguage needs its own list of arguments since the set of
 * include paths among them may be different.
 *
 * @note Unlike an `argv[0]` from `main()` that is conventionally the program's
 * name, each array's zeroth element is its first argument.
 *
 * @sa sources_init_argv()
 */
static array_t ptu_argv[2] = {
  ARRAY_INIT( sizeof(char*) ),
  ARRAY_INIT( sizeof(char*) ),
};

////////// local functions ////////////////////////////////////////////////////

NODISCARD
static unsigned argv_get_include_index( array_t* );

/////////// inline functions //////////////////////////////////////////////////

/**
 * Gets whether \a s is likely an option's argument.
 *
 * @param s The string to check.  May be NULL.
 * @return Returns `true` only if \a is likely an option's argument.
 */
NODISCARD
static inline bool is_opt_arg( char const *s ) {
  return s != NULL && s[0] != '\0' && (s[0] != '-' || s[1] == '\0');
}

/////////// local functions ///////////////////////////////////////////////////

/**
 * Calls the C or C++ compiler, either **clang**(1) or **gcc**(1), and parses
 * its verbose output to get the list of include search paths that are inserted
 * into \a argv.
 *
 * @param argv A pointer to command-line argument values. An argument of the
 * form <tt>-isystem</tt><i>path</i> is inserted for each search path.
 * @param compiler_path The path of the C or C++ compiler to use.
 * @param lang The language to get the search paths for.
 */
static void argv_add_include_paths( array_t *argv, char const *compiler_path,
                                    enum CXLanguageKind lang ) {
  assert( argv != NULL );
  assert( compiler_path != NULL );
  assert( lang != CXLanguage_Invalid );

  static char const COMMAND[] =
    "%s"          // compiler path
    " -E"         // run only the preprocessor stage
    " -v"         // show verbose output
    " -x%s"       // set language: c or c++
    " -"          // read from stdin
    " </dev/null" // set stdin to /dev/null
    " 2>&1";      // redirect stderr to stdout

  char *command = NULL;
  asprintf_or_exit(
    &command, COMMAND, compiler_path,
    lang == CXLanguage_CPlusPlus ? "c++" : "c"
  );

  FILE *const fcompiler = popen( command, "r" );
  free( command );
  if ( fcompiler == NULL )
    goto error;                         // LCOV_EXCL_LINE

  bool      found_search_start = false;
  bool      found_search_end = false;
  char     *line_buf = NULL;
  size_t    line_cap = 0;

  while ( getline( &line_buf, &line_cap, fcompiler ) != -1 ) {
    if ( strcmp( line_buf, COMPILER_SEARCH_START "\n" ) == 0 ) {
      found_search_start = true;
      break;
    }
  } // while
  if ( !found_search_start )
    goto done;

  size_t  isystem_argi = argv_get_include_index( argv );
  ssize_t line_len;

  while ( (line_len = getline( &line_buf, &line_cap, fcompiler )) != -1 ) {
    if ( strcmp( line_buf, COMPILER_SEARCH_END "\n" ) == 0 ) {
      found_search_end = true;
      break;
    }

#ifdef __APPLE__
    // On macOS, the C compiler's include search paths include frameworks
    // directories denoted by having paths followed by " (framework
    // directory)".  These don't contain .h files directly, so there's no point
    // in including them.
    static char FRAMEWORK_DIR[] = "(framework directory)\n";
    if ( str_ends_with( line_buf, FRAMEWORK_DIR, STRLITLEN( FRAMEWORK_DIR ) ) )
      continue;
#endif /* __APPLE__ */

    char const *const include_path =
      strn_trim( line_buf, STATIC_CAST( size_t, line_len ) );
    if ( unlikely( path_is_relative( include_path ) ) )
      continue;                         // LCOV_EXCL_LINE

    char *new_arg = NULL;
    asprintf_or_exit( &new_arg, "-isystem%s", include_path );
    *(char**)array_insert( argv, isystem_argi++, 1 ) = new_arg;
  } // while

done:
  free( line_buf );

  // To prevent a SIGPIPE, drain the pipe by reading any remaining output.
  char drain_buf[ BUFSIZ ];
  while ( fread( drain_buf, 1, sizeof drain_buf, fcompiler ) > 0 )
    ;

  int status = pclose( fcompiler );
  if ( status == -1 )
    goto error;                         // LCOV_EXCL_LINE

  if ( WIFEXITED( status ) ) {
    status = WEXITSTATUS( status );
    switch ( status ) {
      case 0:
        if ( !found_search_start ) {
          print_warning(
            "\"" COMPILER_SEARCH_START "\" not found in \"%s\" output\n",
            compiler_path
          );
        }
        else if ( !found_search_end ) {
          print_warning(
            "\"" COMPILER_SEARCH_END "\" not found in \"%s\" output\n",
            compiler_path
          );
        }
        return;
      case 127:                         // POSIX shell "file not found"
        errno = ENOENT;
        goto error;
      default:
        // LCOV_EXCL_START
        fatal_error( EX_UNAVAILABLE,
          "\"%s\": invocation failed with status %d\n", compiler_path, status
        );
        // LCOV_EXCL_STOP
    } // switch
  }

  // LCOV_EXCL_START
  if ( WIFSIGNALED( status ) ) {
    int const sig = WTERMSIG( status );
    fatal_error( EX_UNAVAILABLE,
      "shell executing \"%s\" killed by signal %d: %s\n",
      compiler_path, sig, strsignal( sig )
    );
  }
  else {
    fatal_error( EX_UNAVAILABLE,
      "shell executing \"%s\" terminated abnormally\n",
      compiler_path
    );
  }
  // LCOV_EXCL_STOP

error:
  fatal_error( EX_UNAVAILABLE,
    "\"%s\": invocation failed: %s\n",
    compiler_path, tidy_strerror( "process error" )
  );
}

/**
 * Gets the index within \a argv to insert include-path options.
 *
 * @param argv An array of command-line options.
 * @return Returns said index.
 */
NODISCARD
static unsigned argv_get_include_index( array_t *argv ) {
  assert( argv != NULL );

  size_t const argc = argv->len;
  unsigned first_arg_after = 0;
  char const *long_opt = NULL;

  for ( size_t i = 0; i < argc; ++i ) {
    char const *argv_i = *(char const**)array_at_nc( argv, i );

    if ( STRNCMPLIT( argv_i, "-I" ) == 0 ) {
      if ( argv_i[2] == '\0' ) {       // -I <dir>
        if ( ++i >= argc )
          goto short_opt_requires_argument;
        argv_i = *(char const**)array_at_nc( argv, i );
        if ( !is_opt_arg( argv_i ) )
          goto short_opt_requires_argument;
      }
      first_arg_after = STATIC_CAST( unsigned, i ) + 1;
      continue;
    }

    static char const *const LONG_INCLUDE_OPTIONS[] = {
      "--include-directory-after",
      "--include-directory",
      "-isystem-after",
      "-cxx-isystem",
      "-idirafter",
      "-isystem",
      "-iquote",
    };

    FOREACH_ARRAY_ELEMENT( char const*, popt, LONG_INCLUDE_OPTIONS ) {
      long_opt = *popt;
      size_t const opt_len = strlen( long_opt );
      if ( strncmp( argv_i, long_opt, opt_len ) == 0 ) {
        char const *const argv_rest = argv_i + opt_len;
        char const *opt_arg = NULL;

        switch ( argv_rest[0] ) {
          case '\0':                    // --<long_opt> <dir>
            if ( ++i >= argc )
              goto long_opt_requires_argument;
            opt_arg = *(char const**)array_at_nc( argv, i );
            break;
          case '=':                     // --<long_opt>=<dir>
            opt_arg = argv_rest + 1;
            break;
          default:                      // --<long_opt><dir>
            opt_arg = argv_rest;
            break;
        } // switch

        if ( !is_opt_arg( opt_arg ) )
          goto long_opt_requires_argument;
        first_arg_after = STATIC_CAST( unsigned, i ) + 1;
      }
    } // for
  } // for

  return first_arg_after;

long_opt_requires_argument:
  assert( long_opt != NULL );
  fatal_error( EX_USAGE,
    "\"%s%s\" requires an argument\n",
    long_opt[0] == '-' ? "" : "--", long_opt
  );

short_opt_requires_argument:
  fatal_error( EX_USAGE, "\"-I\" requires an argument\n" );
}

/**
 * Checks option combinations for semantic errors.
 */
static void check_options( void ) {
  options_check_exclusive( COPT(HELP) );
  options_check_exclusive( COPT(VERSION) );
}

/**
 * Gets whether \a opt is a compiler option that takes its argument as a
 * separate command-line argument and whose argument is likely to be a file
 * that could be mistaken for a source file, e.g., `-include foo.h`.
 *
 * @remarks This is _not_ a list of all compiler options that take a separate
 * argument.  It's only those whose argument could look like a source file.
 * For example, `-I` isn't included since the argument of `-I` is a directory
 * that doesn't (normally) have a source file extension.
 *
 * @note If a compiler option that belongs here is missing, the worst that
 * happens is that its argument is treated as an additional source file.
 *
 * @param opt The command-line argument to check.
 * @return Returns `true` only if \a opt is such an option.
 *
 * @sa is_source_arg()
 */
NODISCARD
static bool is_compiler_opt_file_arg( char const *opt ) {
  assert( opt != NULL );

  static char const *const FILE_ARG_OPTIONS[] = {
    "-imacros",
    "-include",
    "-include-pch",
    "-MF",
    "-MJ",
    "-MQ",
    "-MT",
    "-o",
    "--output",
    "-Xassembler",
    "-Xclang",
    "-Xlinker",
    "-Xpreprocessor",
  };

  FOREACH_ARRAY_ELEMENT( char const*, popt, FILE_ARG_OPTIONS ) {
    if ( strcmp( opt, *popt ) == 0 )
      return true;
  } // for

  return false;
}

/**
 * Gets whether \a arg is likely a source file as opposed to an option or an
 * option's argument.
 *
 * @remarks
 * @parblock
 * An argument is a source file only if _all_ of the following are true:
 *
 *  + It doesn't start with `-` (that includes `-` alone for standard input).
 *
 *  + The preceding argument isn't an option that takes a file as its argument
 *    (see is_compiler_opt_file_arg()).
 *
 *  + Either \a x_lang is not `CXLanguage_Invalid` (because a `-x`/`--language`
 *    option is in effect, in which case the extension, if any, doesn't matter)
 *    or \a arg has a recognized source file extension.
 *
 * @endparblock
 *
 * @note With a `-x`/`--language` option in effect, the argument of any option
 * that takes a separate argument that isn't in is_compiler_opt_file_arg()
 * (e.g., the `dir` in `-I dir`) would be mistaken for a source file.
 *
 * @param arg The command-line argument to check.
 * @param prev_arg The argument that preceded \a arg, if any.
 * @param x_lang The language set by the most recent `-x`/`--language` option,
 * if any.
 * @return Returns `true` only if \a arg is likely a source file.
 *
 * @sa is_compiler_opt_file_arg()
 */
NODISCARD
static bool is_source_arg( char const *arg, char const *prev_arg,
                           enum CXLanguageKind x_lang ) {
  assert( arg != NULL );

  if ( arg[0] == '-' || arg[0] == '\0' )
    return false;
  if ( prev_arg != NULL && is_compiler_opt_file_arg( prev_arg ) )
    return false;
  if ( x_lang != CXLanguage_Invalid )
    return true;
  char const *const ext = path_ext( arg );
  if ( ext == NULL )
    return false;
  tidy_ext const *const text = ext_find( ext );
  return text != NULL;
}

/**
 * Checks whether the \a argv[\a *pargi] is `-Xtidy` and followed by a
 * subsequent option.
 *
 * @param argc The command-line argument count from `main()`.
 * @param argv The command-line argument values from `main()`.
 * @param pargi A pointer to the current argument index variable.  It's
 * incremented only if returning `true`.
 * @return Returns `true` only if `argv[*pargi]` is `-Xtidy` and is followed by
 * a subsequent option.
 */
NODISCARD
static bool is_Xtidy_opt( int argc, char const *const argv[], int *pargi ) {
  assert(   argc > 0 );
  assert(   argv != NULL );
  assert(  pargi != NULL );
  assert( *pargi < argc );

  if ( strcmp( argv[ *pargi ], "-Xtidy" ) != 0 )
    return false;
  if ( ++*pargi >= argc )               // -Xtidy (nothing)
    goto error;
  if ( argv[ *pargi ][0] != '-' )       // -Xtidy A (non-option)
    goto error;
  if ( isalnum( argv[ *pargi ][1] ) )   // -Xtidy -A (short option)
    return true;
  if ( argv[ *pargi ][1] == '-' && isalnum( argv[ *pargi ][2] ) )
    return true;                        // -Xtidy --A (long option)

error:
  fatal_error( EX_USAGE, "-Xtidy requires subsequent option\n" );
}

/**
 * Gets the language corresponding to \a name.
 *
 * @param name The language name.  Must be one of `"c"`, `"c++"`, or `"none"`.
 * @param rv_lang Receives the language corresponding to \a name.
 * @return Returns `true` only if \a name is valid.
 */
static bool lang_name_find( char const *name, enum CXLanguageKind *rv_lang ) {
  assert( name != NULL );
  assert( rv_lang != NULL );

  static char const *const LANG_NAMES[] = { "c", "c++", "none" };

  FOREACH_ARRAY_ELEMENT( char const*, pname, LANG_NAMES ) {
    if ( strcmp( name, *pname ) != 0 )
      continue;
    switch ( (*pname)[1] ) {
      case '\0': *rv_lang = CXLanguage_C;         break;
      case '+' : *rv_lang = CXLanguage_CPlusPlus; break;
      case 'o' : *rv_lang = CXLanguage_Invalid;   break;
      default  : UNEXPECTED_INT_VALUE( (*pname)[1] );
    } // switch
    return true;
  } // for

  return false;
}

/**
 * Moves **include-tidy** specific command-line options to a separate array.
 *
 * @remarks
 * @parblock
 * Command-line options of the form:
 *
 *  + <tt>-Xtidy</tt> _option_ have <tt>-Xtidy</tt> removed and _option_ moved
 *    to \a *ptidy_argv.
 *  + <tt>-I</tt><i>path</i> or <tt>-I</tt> <i>path</i> copied to \a
 *    *ptidy_argv.
 *  + <tt>-isystem</tt><i>path</i>, <tt>-isystem=</tt><i>path</i>, or
 *    <tt>-isystem</tt> <i>path</i> copied to \a *ptidy_argv, but as
 *    <tt>-I</tt><i>path</i>.
 *  + Same as above, but for also <tt>-cxx-system</tt>, <tt>-idirafter</tt>,
 *    <tt>-iquote</tt>, <tt>-isystem-after</tt>, <tt>--include-directory</tt>,
 *    and <tt>--include-directory-after</tt>.
 *  + <tt>--help</tt>, <tt>-h</tt>, <tt>--version</tt>, or <tt>-v</tt> are
 *    moved to \a *ptidy_argv.
 *  + <tt>-x</tt> _lang_ or <tt>--language=</tt>_lang_ are checked and used to
 *    determine the return value, but are left in \a argv.
 *
 * All other options and arguments are left as-is in \a argv.  Examples:
 *
 *      include-tidy --help
 *
 *          argc = 1
 *          argv[0] = "include-tidy"
 *          argv[1] = NULL
 *
 *          tidy_argc = 2
 *          tidy_argv[0] = "include-tidy"
 *          tidy_argv[1] = "--help"
 *          tidy_argv[2] = NULL
 *
 *      include-tidy -Xtidy --foo -DNDEBUG -I/opt/local/include bar.c
 *
 *          argc = 4
 *          argv[0] = "include-tidy"
 *          argv[1] = "-DNDEBUG"
 *          argv[2] = "-I/opt/local/include"
 *          argv[3] = "bar.c"
 *          argv[4] = NULL
 *
 *          tidy_argc = 3
 *          tidy_argv[0] = "include-tidy"
 *          tidy_argv[1] = "--foo"
 *          tidy_argv[2] = "-I/opt/local/include"
 *          tidy_argv[3] = NULL
 * @endparblock
 *
 * @param pargc A pointer to the command-line argument count from `main()`.  On
 * return, it's set to the number of remaining options for libclang.
 * @param argv The command-line argument values from `main()`.
 * @param ptidy_argc A pointer to receive the argument count for **include-
 * tidy** specific options.
 * @param ptidy_argv A pointer to receive the argument values for **include-
 * tidy** specific options.  The caller is responsible for free'ing the array
 * of pointers to strings, but _not_ the strings themselves since they point at
 * strings from \a argv.
 * @return Returns The language set by the last `-x`/`--language` option, if
 * any, or `CXLanguage_Invalid`.
 */
static enum CXLanguageKind move_tidy_args( int *pargc, char const *argv[],
                                           int *ptidy_argc,
                                           char const **ptidy_argv[] ) {
  assert(  pargc != NULL );
  assert( *pargc > 0 );
  assert(   argv != NULL );
  assert(  ptidy_argc != NULL );
  assert(  ptidy_argv != NULL );

  int const argc = *pargc;
  int new_argc = 1, tidy_argc = 1;
  char const *opt = NULL;
  enum CXLanguageKind rv_file_lang = CXLanguage_Invalid;
  enum CXLanguageKind x_lang = CXLanguage_Invalid;

  char const **const tidy_argv =
    MALLOC( char*, STATIC_CAST( size_t, argc ) + 1/*NULL*/ );
  tidy_argv[0] = argv[0];

  for ( int i = 1; i < argc; ++i ) {

    if ( strcmp( argv[i], "--" ) == 0 ) {
      while ( i < argc )                    // keep "--" and all that follows
        argv[ new_argc++ ] = argv[i++];
      break;
    }

    if ( is_Xtidy_opt( argc, argv, &i ) ) {
      tidy_argv[ tidy_argc++ ] = argv[i];
      if ( isalnum( argv[i][1] ) ) {            // short opt
        for ( opt = &argv[i][1]; *opt != '\0'; ++opt ) {
          struct option const *const option = option_get_short( *opt );
          if ( option == NULL )
            fatal_error( EX_USAGE, "'%c': %s\n", *opt, INVALID_XTIDY_OPTION );
          if ( option->val == COPT(FILES) )
            rv_file_lang = x_lang;
          if ( option->has_arg == required_argument ) {
            if ( opt[1] != '\0' )               // -<opt><arg>
              break;
            if ( ++i >= argc || !is_opt_arg( argv[i] ) )
              goto short_opt_requires_argument;
            tidy_argv[ tidy_argc++ ] = argv[i]; // -<opt> <arg>
            break;
          }
        } // for
      }
      else {                                    // must be long opt
        assert( argv[i][1] == '-' );
        opt = &argv[i][2];
        struct option const *const option = option_get_long( opt );
        if ( option == NULL )
          fatal_error( EX_USAGE, "\"%s\": %s\n", opt, INVALID_XTIDY_OPTION );
        if ( option->val == COPT(FILES) )
          rv_file_lang = x_lang;
        if ( option->has_arg == required_argument ) {
          char *const equal = strchr( opt, '=' );
          if ( equal != NULL ) {                // --<long_opt>=<value>
            if ( equal[1] == '\0' ) {
              *equal = '\0';
              goto long_opt_requires_argument;
            }
          }
          else {                                // --<long_opt> <value>
            if ( ++i >= argc || !is_opt_arg( argv[i] ) )
              goto long_opt_requires_argument;
            tidy_argv[ tidy_argc++ ] = argv[i];
          }
        }
      }
      continue;
    }

    int i_copy = i;
    char const *lang_value = argv_get_short_value( argc, argv, 'x', &i_copy );
    if ( lang_value == NULL )
      lang_value = argv_get_long_value( argc, argv, "language", &i_copy );
    if ( lang_value != NULL ) {
      if ( !lang_name_find( lang_value, &x_lang ) ) {
        fatal_error( EX_USAGE,
          "\"%s\": invalid value for -x/--language;"
          " must be one of \"c\", \"c++\", or \"none\"\n",
          lang_value
        );
      }
      //
      // Don't "continue" here: leave -x/--language and its value in argv so
      // sources_from_argv() can apply it to the source files that follow it.
      //
    }

    if ( STRNCMPLIT( argv[i], "-I" ) == 0 ) {
      argv[ new_argc++ ] = argv[i];
      tidy_argv[ tidy_argc++ ] = argv[i];
      if ( argv[i][2] == '\0' ) {               // -I <dir>
        if ( ++i >= argc || !is_opt_arg( argv[i] ) ) {
          opt = "I";
          goto short_opt_requires_argument;
        }
        argv[ new_argc++ ] = argv[i];
        tidy_argv[ tidy_argc++ ] = argv[i];
      }
      continue;
    }

    static char const *const LONG_INCLUDE_PATH_OPTIONS[] = {
      "--include-directory",
      "--include-directory-after",
      "-cxx-isystem",
      "-idirafter",
      "-iquote",
      "-isystem",
      "-isystem-after",
    };

    FOREACH_ARRAY_ELEMENT( char const*, popt, LONG_INCLUDE_PATH_OPTIONS ) {
      size_t const opt_len = strlen( *popt );
      if ( strncmp( argv[i], *popt, opt_len ) == 0 &&
           argv[i][ opt_len ] != '-' ) {
        argv[ new_argc++ ] = argv[i];
        char const *dir_arg;

        switch ( argv[i][ opt_len ] ) {
          case '\0':                            // --<long_opt> <dir>
            if ( ++i >= argc )
              fatal_error( EX_USAGE, "\"%s\" requires an argument\n", *popt );
            dir_arg = argv[ new_argc++ ] = argv[i];
            break;
          case '=':                             // --<long_opt>=<dir>
            dir_arg = argv[i] + opt_len + 1;
            break;
          default:                              // --<long_opt><dir>
            dir_arg = argv[i] + opt_len;
            break;
        } // switch

        if ( dir_arg[0] == '\0' || dir_arg[0] == '-' ) {
          opt = *popt;
          goto long_opt_requires_argument;
        }

        // Convert option to -I<dir> for include-tidy.
        char *new_arg = NULL;
        asprintf_or_exit( &new_arg, "-I%s", dir_arg );
        tidy_argv[ tidy_argc++ ] = new_arg;

        goto next_argv;
      }
    } // for

    static char const *const OTHER_OPTIONS[] = {
      "--help",     "-h",
      "--version",  "-v",
    };

    FOREACH_ARRAY_ELEMENT( char const*, popt, OTHER_OPTIONS ) {
      size_t const opt_len = strlen( *popt );
      if ( strncmp( argv[i], *popt, opt_len ) == 0 ) {
        tidy_argv[ tidy_argc++ ] = argv[i];
        goto next_argv;
      }
    } // for

    argv[ new_argc++ ] = argv[i];

next_argv:;
  } // for

  argv[ new_argc ] = tidy_argv[ tidy_argc ] = NULL;

  *pargc = new_argc;
  *ptidy_argc = tidy_argc;
  *ptidy_argv = tidy_argv;
  return rv_file_lang;

long_opt_requires_argument:
  assert( opt != NULL );
  if ( opt[0] == '-' )
    fatal_error( EX_USAGE, "\"%s\" requires an argument\n", opt );
  fatal_error( EX_USAGE, "\"--%s\" requires an argument\n", opt );

short_opt_requires_argument:
  assert(  opt != NULL );
  assert( isalnum( *opt ) );
  fatal_error( EX_USAGE, "\"-%c\" requires an argument\n", *opt );
}

/**
 * Adds a tidy_source for \a source_path, deducing its language from \a x_lang
 * or, if that is `CXLanguage_Invalid`, from its extension.
 *
 * @param source_path The path of the source file to be tidied.
 * @param x_lang The language specified by the most recent `-x`/`--language`
 * option, if any.
 * @param rv_sources An array to receive the new tidy_source.
 */
static void source_add( char const *source_path, enum CXLanguageKind x_lang,
                        array_t *rv_sources ) {
  if ( x_lang == CXLanguage_Invalid ) {
    char const *const ext = path_ext( source_path );
    if ( ext == NULL ) {
      fatal_error( EX_USAGE,
        "\"%s\": can't deduce language without extension"
        "; use -x/--language\n", source_path
      );
    }
    tidy_ext const *const text = ext_find( ext );
    if ( text == NULL ) {
      fatal_error( EX_USAGE,
        "\"%s\": can't deduce language from extension"
        "; use -x/--language\n", source_path
      );
    }
    x_lang = text->lang;
  }

  tidy_source source = {
    .path = strdup_or_exit( path_no_dot_slash( source_path ) ),
    .lang = x_lang
  };
  *(tidy_source*)array_push_back( rv_sources ) = source;
}

/**
 * Creates a tidy_source object for each source file given in \a argv and adds
 * them to \a rv_sources.
 *
 * @remarks
 * @parblock
 * Source files, `-x`/`--language` options and their values, and `--` are
 * removed from \a argv (in place) leaving only the options for libclang.
 * Source files may appear anywhere in \a argv.
 *
 * An argument is a source file if it doesn't start with `-`, has a recognized
 * source file extension (or a `-x`/`--language` option is in effect), and
 * isn't the argument of an option like `-include` or `-o`.  Every argument
 * after `--` is a source file regardless.
 *
 * A `-x`/`--language` option applies to every source file that follows it.
 * @endparblock
 *
 * @param argc The command-line argument count from `main()`.
 * @param argv The command-line argument values from `main()`.
 * @param rv_sources An array to receive the tidy_source files to be tidied.
 * @return Returns \a argc without all the source files, language options, and
 * `--`.
 *
 * @sa is_source_arg()
 * @sa move_tidy_args()
 * @sa source_add()
 * @sa sources_from_file()
 */
static int sources_from_argv( int argc, char const *argv[],
                              array_t *rv_sources ) {
  assert( argc > 0 );
  assert( argv != NULL );
  assert( rv_sources != NULL );

  int new_argc = 1;
  char const *prev_arg = NULL;          // previous libclang argument, if any
  enum CXLanguageKind x_lang = CXLanguage_Invalid;

  for ( int i = 1; i < argc; ++i ) {
    if ( strcmp( argv[i], "--" ) == 0 ) {
      //
      // Everything after "--" is a source file, no matter what it looks like.
      //
      for ( ++i; i < argc; ++i )
        source_add( argv[i], x_lang, rv_sources );
      break;
    }

    char const *lang_value = argv_get_short_value( argc, argv, 'x', &i );
    if ( lang_value == NULL )
      lang_value = argv_get_long_value( argc, argv, "language", &i );
    if ( lang_value != NULL ) {
      MAYBE_UNUSED bool const is_lang_valid =
        lang_name_find( lang_value, &x_lang );
      // Value of -x/--language was checked in move_tidy_args().
      assert( is_lang_valid );
      prev_arg = NULL;
      continue;
    }

    if ( is_source_arg( argv[i], prev_arg, x_lang ) ) {
      source_add( argv[i], x_lang, rv_sources );
      prev_arg = NULL;
      continue;
    }

    prev_arg = argv[i];
    argv[ new_argc++ ] = argv[i];
  } // for

  argv[ new_argc ] = NULL;
  return new_argc;
}

/**
 * Creates a tidy_source object for each source file path read from \a
 * file_path (or standard input if `-`) and adds it them to \a rv_sources.
 * Blank lines are skipped.
 *
 * @param file_path The path of the text file containing paths of source files
 * to be tidied, one per line.
 * @param x_lang The language specified by the most recent `-x`/`--language`
 * option, if any.
 * @param rv_sources An array to receive the tidy_source files to be tidied.
 *
 * @sa source_add()
 * @sa sources_from_argv()
 */
static void sources_from_file( char const *file_path,
                               enum CXLanguageKind x_lang,
                               array_t *rv_sources ) {
  assert( file_path != NULL );
  assert( rv_sources != NULL );

  bool const is_stdin = strcmp( file_path, "-" ) == 0;
  FILE *const fin = is_stdin ? stdin : fopen( file_path, "r" );
  if ( fin == NULL ) {
    fatal_error( EX_NOINPUT,
      "\"%s\": %s\n", file_path, tidy_strerror( "fopen failed" )
    );
  }

  char   *line = NULL;
  size_t  line_cap = 0;
  ssize_t line_len;

  while ( (line_len = getline( &line, &line_cap, fin )) != -1 ) {
    char const *const path =
      path_no_dot_slash( strn_trim( line, STATIC_CAST( size_t, line_len ) ) );
    if ( path[0] != '\0' )
      source_add( path, x_lang, rv_sources );
  } // while

  free( line );
  bool const had_error = ferror( fin ) != 0;
  if ( !is_stdin )
    fclose( fin );
  if ( had_error ) {
    // LCOV_EXCL_START
    fatal_error( EX_IOERR,
      "\"%s\": %s\n", is_stdin ? "<stdin>" : file_path,
     tidy_strerror( "getline failed" )
    );
    // LCOV_EXCL_STOP
  }
}

/**
 * Initializes every tidy_source's \ref tidy_source::ptu_argv.
 *
 * @param sources The sources to initialize.
 * @param argc The command-line argument count from `main()`.
 * @param argv The command-line argument values from `main()`.
 * @param compiler_path C/C++ compiler path, if any.
 */
static void sources_init_argv( array_t *sources, int argc,
                               char const *const argv[],
                               char const *compiler_path ) {
  assert( sources != NULL );
  assert( argv != NULL );

  static char const *const LIBCLANG_ARGS[] = {
    "-D" TIDY_COMPILER_ID,
    "-Qunused-arguments",
    "-Wno-unknown-warning-option",
  };

  bool did_lang[] = { false, false };   // Do each ptu_argv[i] at most once.

  for ( size_t i = 0; i < sources->len; ++i ) {
    tidy_source *const source = array_at_nc( sources, i );
    bool const is_cxx = source->lang == CXLanguage_CPlusPlus;
    source->ptu_argv = &ptu_argv[ is_cxx ];
    if ( did_lang[ is_cxx ] )
      continue;

    array_t *const pargv = &ptu_argv[ is_cxx ];
    FOREACH_ARRAY_ELEMENT( char const*, parg, LIBCLANG_ARGS )
      *(char const**)array_push_back( pargv ) = *parg;

    for ( int j = 1; j < argc; ++j )
      *(char const**)array_push_back( pargv ) = argv[j];

    did_lang[ is_cxx ] = true;
  } // for

  if ( compiler_path == NULL )
    return;                             // LCOV_EXCL_LINE

  if ( did_lang[0] )
    argv_add_include_paths( &ptu_argv[0], compiler_path, CXLanguage_C );
  if ( did_lang[1] )
    argv_add_include_paths( &ptu_argv[1], compiler_path, CXLanguage_CPlusPlus );
}

////////// extern functions ///////////////////////////////////////////////////

char const* cli_option_help( int short_opt ) {
  assert( short_opt > 0 );
  assert( STATIC_CAST( size_t, short_opt ) < ARRAY_SIZE( OPTIONS_HELP ) );
  char const *const help = OPTIONS_HELP[ short_opt ];
  assert( help != NULL );
  return help;
}

struct option const* cli_option_next( struct option const *option ) {
  return option == NULL ? OPTIONS : (++option)->name == NULL ? NULL : option;
}

void cli_options_init( int argc, char const *argv[], array_t *rv_sources ) {
  assert( argc > 0 );
  assert( argv != NULL );
  assert( rv_sources != NULL );
  ASSERT_RUN_ONCE();

  ipaths_init();

  strbuf_t      err_buf = STRBUF_INIT();
  char const   *opt_compiler_path = OPT_COMPILER_DEFAULT;
  char const   *opt_directory = NULL;
  char const   *opt_files_path = NULL;
  bool          opt_help = false;
  unsigned      opt_version = 0;
  char   *const short_opts = make_short_opts( SOPT(INCLUDE) ":" );
  int           tidy_argc;
  char const  **tidy_argv;
  array_t       tmp_include_paths = ARRAY_INIT( sizeof(char*) );

  enum CXLanguageKind x_lang =
    move_tidy_args( &argc, argv, &tidy_argc, &tidy_argv );

  opterr = 0;                           // suppress default error message
  for (;;) {
    int const short_opt = getopt_long(
      tidy_argc, CONST_CAST( char**, tidy_argv ), short_opts, OPTIONS,
      /*longindex=*/NULL
    );
    if ( short_opt == -1 )
      break;
    switch ( short_opt ) {
      case COPT(ALIGN_COLUMN):;
        if ( !opt_align_column_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s; must be 0-%d\n",
            optarg, option_get_format( short_opt ), OPT_ALIGN_COLUMN_MAX
          );
        }
        break;
      case COPT(ALL_INCLUDES):
        opt_all_includes = true;
        break;
      case COPT(COLOR):
        if ( !opt_color_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s\n",
            optarg, option_get_format( short_opt )
          );
        }
        break;
      case COPT(COMMENT_STYLE):
        if ( !opt_comment_style_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s;"
            " must be one of \"//\", \"/*\", or \"none\"\n",
            optarg, option_get_format( short_opt )
          );
        }
        opt_all_includes = true;
        option_mark_set( COPT(ALL_INCLUDES) );
        break;
      case COPT(COMMENT_SYMBOLS):
        if ( !opt_comment_symbols_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s\n",
            optarg, option_get_format( short_opt )
          );
        }
        opt_all_includes = true;
        option_mark_set( COPT(ALL_INCLUDES) );
        break;
      case COPT(COMPILER):              // already handled
        opt_compiler_path = strcmp( optarg, "none" ) == 0 ? NULL : optarg;
        break;
      case COPT(CONFIG):
        opt_config_path = optarg;
        break;
      case COPT(DEBUG):
        // LCOV_EXCL_START
        opt_debug = true;
        break;
        // LCOV_EXCL_STOP
      case COPT(DIRECTORY):
        opt_directory = optarg;
        break;
      case COPT(DRY_RUN):
        opt_dry_run = true;
        break;
      case COPT(ERROR):
        if ( !opt_error_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s;"
            " must be one of \"violations\", \"always\", or \"never\"\n",
            optarg, option_get_format( short_opt )
          );
        }
        break;
      case COPT(FILES):
        opt_files_path = optarg;
        break;
      case COPT(HELP):
        opt_help = true;
        break;
      case COPT(INCLUDE):
        *(char const**)array_push_back( &tmp_include_paths ) = optarg;
        break;
      case COPT(LINE_LENGTH):
        if ( !opt_line_length_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s; must be 1-%d\n",
            optarg, option_get_format( short_opt ), OPT_LINE_LENGTH_MAX
          );
        }
        break;
      case COPT(NO_CONFIG_LAYERS):
        opt_config_layers = false;
        break;
      case COPT(VERBOSE):
        if ( !opt_verbose_parse( optarg ) ) {
          fatal_error( EX_USAGE,
            "\"%s\": invalid value for %s; must be [" OPT_VERBOSE_ALL "]+\n",
            optarg, option_get_format( short_opt )
          );
        }
        break;
      case COPT(VERSION):
        ++opt_version;
        break;

      case ':':
        // LCOV_EXCL_START: move_tidy_args() checks for missing arguments out
        // of necessity, so this case is never executed; but keep the code just
        // in case.
        fatal_error( EX_USAGE,
          "\"%s\" requires an argument\n",
          option_get_format( short_opt == ':' ? optopt : short_opt )
        );
        // LCOV_EXCL_STOP

      case '?':;
        // Determine whether the invalid option was short or long.
        char const *const invalid_opt = tidy_argv[ optind - 1 ];
        if ( invalid_opt != NULL && STRNCMPLIT( invalid_opt, "--" ) == 0 )
          strbuf_printf( &err_buf, "\"%s\"", invalid_opt + STRLITLEN( "--" ) );
        else
          strbuf_printf( &err_buf, "'%c'", optopt );
        fatal_error( EX_USAGE, "%s: %s\n", err_buf.str, INVALID_XTIDY_OPTION );

      default:
        // LCOV_EXCL_START
        if ( isprint( short_opt ) )
          strbuf_printf( &err_buf, "'%c'", short_opt );
        else
          strbuf_printf( &err_buf, "%d", short_opt );
        INTERNAL_ERROR(
          "%s: unhandled getopt_long() return value\n", err_buf.str
        );
        // LCOV_EXCL_STOP
    } // switch

    option_mark_set( short_opt );
  } // for

  free( short_opts );
  check_options();

  if ( opt_directory != NULL ) {
    //
    // We must chdir() before reading from opt_files_path (if given) or using
    // opt_compiler_path (if given).
    //
    if ( IS_VERBOSE( DIRECTORY ) ) {
      verbose_new_line();
      verbose_printf( "directory = \"%s\"\n", opt_directory );
    }
    if ( chdir( opt_directory ) != 0 ) {
      fatal_error( EX_IOERR,
        "\"%s\": %s\n", opt_directory, tidy_strerror( "chdir failed" )
      );
    }
  }

  int const new_argc = sources_from_argv( argc, argv, rv_sources );
  if ( opt_files_path != NULL )
    sources_from_file( opt_files_path, x_lang, rv_sources );
  sources_init_argv( rv_sources, new_argc, argv, opt_compiler_path );

  FOREACH_ARRAY_ELEMENT( array_t, pargv, ptu_argv ) {
    for ( size_t i = 0; i < pargv->len; ++i ) {
      char const *const argi = *(char const**)array_at_nc( pargv, i );
      if ( STRNCMPLIT( argi, "-isystem" ) == 0 ) {
        char const *const path = argi + STRLITLEN( "-isystem" );
        *(char const**)array_push_back( &tmp_include_paths ) = path;
      }
    } // for
  } // for

  if ( IS_VERBOSE( ARGS ) ) {
    // LCOV_EXCL_START: -I, -isystem, etc., options contain absolute paths.
    array_t const *const argv_array = &ptu_argv[ ptu_argv[1].len > 0 ];
    char const *const *const clang_argv = argv_array->elements;

    verbose_new_section( /*printed_header=*/NULL );
    verbose_printf( "libclang argv:\n" );
    verbose_printf( "  %2d = \"%s\"\n", 0, PACKAGE );
    for ( size_t i = 0; i < argv_array->len; ++i )
      verbose_printf( "  %2zu = \"%s\"\n", i+1, clang_argv[i] );

    verbose_new_section( /*printed_header=*/NULL );
    verbose_printf( "tidy argv:\n" );
    for ( int i = 0; i < tidy_argc; ++i )
      verbose_printf( "  %2d = \"%s\"\n", i, tidy_argv[i] );
    // LCOV_EXCL_STOP
  }

  free( tidy_argv );

  if ( opt_help )
    print_usage( argc > 1 ? EX_USAGE : EX_OK );
  if ( opt_version > 0 ) {
    if ( argc > 1 )                     // include-tidy --version foo
      print_usage( EX_USAGE );
    // LCOV_EXCL_START
    print_version( /*verbose=*/opt_version > 1 );
    exit( EX_OK );
    // LCOV_EXCL_STOP
  }
  if ( !opt_dry_run && rv_sources->len == 0 )
    fatal_error( EX_USAGE, "no source files given\n" );

  // tmp_include_paths is needed because we have to defer calling ipath_add()
  // until after chdir() (if called).
  ipath_add( "." );
  for ( size_t i = 0; i < tmp_include_paths.len; ++i ) {
    char const *const *const ppath = array_at_nc( &tmp_include_paths, i );
    ipath_add( *ppath );
  } // for
  array_cleanup( &tmp_include_paths, /*free_fn=*/NULL );

  fflush( stdout );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
