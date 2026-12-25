// redecl<int> is an implicit instantiation located at the definition of redecl
// rather than at the redeclaration that follows it.

#include "cxx-spec-redecl.hpp"

int main() {
  redecl<int> r;
  (void)r;
}

// vim:set et sw=2 ts=2:
