// The variable's type is an explicit specialization of holder, but the
// TemplateRef for key refers to a different template.

#include "cxx-spec-other-key.hpp"
#include "cxx-spec-other.hpp"

int main() {
  holder<key<int>> h;
  (void)h;
}

// vim:set et sw=2 ts=2:
