#ifndef CLASS_SPEC_MEMBER_HPP
#define CLASS_SPEC_MEMBER_HPP

template<typename T>
struct Box {
};

template<>
struct Box<char> {
  static constexpr int capacity = 8;
};

#endif
