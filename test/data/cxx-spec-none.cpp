// The TemplateRef is to traits, but the variable's type is plain that isn't a
// specialization of anything.

#include "cxx-spec-none-traits.hpp"

int main() {
  traits<int>::type x;
  (void)x;
}

// vim:set et sw=2 ts=2:
