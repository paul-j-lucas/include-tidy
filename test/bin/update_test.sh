#! /usr/bin/env bash
##
#       include-tidy -- #include tidier
#       test/bin/update_test.sh
#
#       Copyright (C) 2026  Paul J. Lucas
#
#       This program is free software: you can redistribute it and/or modify
#       it under the terms of the GNU General Public License as published by
#       the Free Software Foundation, either version 3 of the License, or
#       (at your option) any later version.
#
#       This program is distributed in the hope that it will be useful,
#       but WITHOUT ANY WARRANTY; without even the implied warranty of
#       MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#       GNU General Public License for more details.
#
#       You should have received a copy of the GNU General Public License
#       along with this program.  If not, see <http://www.gnu.org/licenses/>.
##

# Uncomment the following line for shell tracing.
#set -x

########## Functions ##########################################################

error() {
  exit_status=$1; shift
  echo $ME: $*
  exit $exit_status
}

local_basename() {
  ##
  # Autoconf, 11.15:
  #
  # basename
  #   Not all hosts have a working basename. You can use expr instead.
  ##
  expr "//$1" : '.*/\(.*\)'
}

fail() {
  echo FAIL $TEST_NAME
}

test_include_tidy() {
  echo '$ include-tidy' $@
  include-tidy $@ 2>&1
  STATUS=$?
  echo
  return $STATUS
}

usage() {
  cat >&2 <<END
usage: $ME -s srcdir test ...
END
  exit 1
}

########## Begin ##############################################################

ME=$(local_basename "$0")

########## Process command-line ###############################################

while getopts B:s: opt
do
  case $opt in
  B) ABS_TOP_BUILDDIR="$OPTARG" ;;
  s) TOP_SRCDIR="$OPTARG" ;;
  ?) usage ;;
  esac
done
shift $(( OPTIND - 1 ))

[ $# -ge 1 ] || usage

########## Initialize #########################################################

[ "$ABS_TOP_BUILDDIR" ] || error 78 '$ABS_TOP_BUILDDIR not set'
[ "$TOP_SRCDIR" ] || error 78 '$TOP_SRCDIR not set'

[ "$TMPDIR" ] || TMPDIR=/tmp
trap "x=$?; rm -f $TMPDIR/*_$$_* 2>/dev/null; exit $x" EXIT HUP INT TERM

##
# The automake framework sets $srcdir. If it's empty, it means this script was
# called by hand, so set it ourselves.
##
[ "$srcdir" ] || srcdir="."

DATA_DIR="$srcdir/data"
EXPECTED_DIR="$srcdir/expected"
ACTUAL_OUTPUT="$TMPDIR/include_tidy_test_output_$$_"

# If you update any of this, update the same in run_test.sh also.
export INCLUDE_TIDY_TEST=eh
TIDY_TEST_CXXFLAGS="-std=c++20"
TIDY_TEST_BASE_OPTIONS="-Xtidy --directory=data"
TIDY_TEST_CONFIG="-Xtidy --config=../$TOP_SRCDIR/etc/config.toml"
TIDY_TEST_OPTIONS="$TIDY_TEST_BASE_OPTIONS -Xtidy --no-config-layers"

##
# Must put $ABS_TOP_BUILDDIR/src first in PATH so we get the correct version of
# include-tidy.
##
PATH="$ABS_TOP_BUILDDIR/src:$PATH"

##
# Disable core dumps so we won't fill up the disk with them if a bunch of tests
# crash.
##
ulimit -c 0

########## Update tests #######################################################

reset_test_env() {
  # If you update any of this, update the same in run_test.sh also.
  unset XDG_CONFIG_HOME
  unset XDG_CONFIG_DIRS
}

update_include_tidy_test() {
  TEST_PATH="$1"
  TEST_NAME=$(local_basename "$TEST_PATH")
  EXPECTED_OUTPUT="$EXPECTED_DIR/$(echo $TEST_NAME | sed s/test$/out/)"

  echo $TEST_NAME

  # Dot-execute the test so we get its value of EXPECTED_EXIT.
  reset_test_env
  . $TEST > $ACTUAL_OUTPUT 2>&1

  ACTUAL_EXIT=$?
  if [ "$ACTUAL_EXIT" -eq "$EXPECTED_EXIT" ]
  then mv "$ACTUAL_OUTPUT" "$EXPECTED_OUTPUT"
  else fail
  fi
}

for TEST in $*
do
  case "$TEST" in
  *.test) update_include_tidy_test "$TEST" ;;
  esac
done

# vim:set et sw=2 ts=2:
