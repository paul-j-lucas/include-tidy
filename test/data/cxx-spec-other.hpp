#ifndef cxx_spec_other_hpp
#define cxx_spec_other_hpp

#include "cxx-spec-other-key.hpp"

template<typename T>
struct holder { };

template<>
struct holder<key<int>> { };

#endif
// vim:set et sw=2 ts=2:
