#include "class-spec-member.hpp"

struct Buffer : Box<char> {
  // visit_FieldDecl() looks up "capacity" by name, which finds it through the
  // base class and adds it without applying any IWYU exception.
  char data[ capacity ];
};
