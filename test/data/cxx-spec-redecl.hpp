#ifndef cxx_spec_redecl_hpp
#define cxx_spec_redecl_hpp

template<typename T>
struct redecl { };

// This redeclaration AFTER the definition is what matters: the template's and
// the instantiation's locations differ.
template<typename T>
struct redecl;

#endif
// vim:set et sw=2 ts=2:
