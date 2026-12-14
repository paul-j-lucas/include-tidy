#ifndef INCOMPLETE_TYPE_H
#define INCOMPLETE_TYPE_H

struct point {
  int x;
  int y;
};

// A typedef for an array type of unknown size (an incomplete type).
typedef struct point points_t[];

#endif /* INCOMPLETE_TYPE_H */
