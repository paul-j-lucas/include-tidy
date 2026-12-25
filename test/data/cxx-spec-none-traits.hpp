#ifndef cxx_spec_none_traits_hpp
#define cxx_spec_none_traits_hpp

struct plain { };

template<typename T>
struct traits {
  using type = plain;
};

#endif
// vim:set et sw=2 ts=2:
