// box<int*> is an implicit instantiation of the partial specialization, so the
// header declaring the latter is the one needed.

#include "cxx-spec-partial.hpp"

int main() {
  box<int*> b;
  (void)b;
}

// vim:set et sw=2 ts=2:
