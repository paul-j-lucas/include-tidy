# include-tidy

## Introduction

**include-tidy** (Tidy) is a command-line tool
that allows you to tidy-up the set of `#include` directives
used in either a C or C++ source file,
specifically:

+ For every symbol (macro, type, variable, or function) that you reference
  in a source file, you should directly `#include` the header
  that declares that symbol.

That means **Tidy** will print the `#include` directives
for every header your source file:

1. Is missing (and so should be added).
2. Is unneeded (and so should be deleted).

**Tidy** has the same purpose as
[**include-what-you-use**](https://include-what-you-use.org) (IWYU),
but:

+ **Tidy** uses [TOML](https://toml.io/) with an intuitive schema
  for its configuration files.

+ All configuration is done via configuration files.
  Your source code does not need to be modified
  by adding special comments
  to tweak **Tidy**'s behavior.

+ **Tidy** supports configuration file _layering_,
  that is you can have multiple configration files:
  one for a subdirectory (to configure files only in that directory),
  project directory (to configure a project as a whole),
  home directory (personal preferences),
  and a site-wide directory.

+ IWYU has a number of
  [issues](https://github.com/include-what-you-use/include-what-you-use/issues).

## Dependencies

**Tidy** has the following dependencies:

+ [Libclang](https://clang.llvm.org/docs/LibClang.html)
  (typically installed as part of either a `clang`
  or `clang-devel`
  package,
  if not from source).

+ The [`llvm-config`](https://llvm.org/docs/CommandGuide/llvm-config.html)
  command
  (typically installed as part of either an `llvm`
  or `llvm-devel`
  package,
  if not from source).

+ The [clang](https://clang.llvm.org)
  or [gcc](https://gcc.gnu.org)
  compiler.

Although Clang and LLVM are often packaged seperately,
their versions increment in lockstep,
so you _should_ install the same version for both.

**Tidy** was written against version 21.x of Libclang.
(Hopefully, **Tidy** will continue to work with future versions.)
**Tidy** is known _not_ to work correctly
with version 18.
Nothing is known about either versions 19 or 20.

## Installation

The git repository contains only the necessary source code.
Things like `configure` are _derived_ sources and
[should not be included in repositories](http://stackoverflow.com/a/18732931).
If you have
[`autoconf`](https://www.gnu.org/software/autoconf/),
[`automake`](https://www.gnu.org/software/automake/),
and
[`m4`](https://www.gnu.org/software/m4/)
installed,
you can generate `configure` yourself by doing:

    ./bootstrap

Or you can download a
[released version](https://github.com/paul-j-lucas/include-tidy/releases)
that contains `configure`.
In either case,
then follow the generic installation instructions
given in `INSTALL`.

If you would like to generate the developer documentation,
you will also need
[Doxygen](http://www.doxygen.org/);
then do:

    make doc                            # or: make docs

Since **Tidy** uses
[Autotools](https://en.wikipedia.org/wiki/GNU_Autotools)
that is exclusively for Unix-like environments,
**Tidy**
(or any other software that uses Autotools)
will not compile
nor run
on native Windows.
If you're determined to run **Tidy** on Windows,
you might try one of
[Cygwin](https://www.cygwin.com),
[MinGW-64](https://www.mingw-w64.org),
or
[WSL](https://learn.microsoft.com/en-us/windows/wsl/).

## AI Use

The features,
architecture,
organization,
algorithms,
logic,
and
documentation
were designed
and written
by me.
AI was used selectively
to find bugs,
suggest fixes,
create some unit or coverage tests,
and write first drafts of some comments.
All AI-suggested changes
were reviewed,
modified to conform to code or style conventions,
or refactored to fit within the architecture,
and integrated manually.

**Paul J. Lucas**  
San Francisco Bay Area, California, USA  
26 December 2026
