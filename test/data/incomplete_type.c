//
// This example tests the code in visit_MemberRefExpr():
//
//      if ( !tidy_Cursor_isTypeComplete( type_csr ) )
//        break;
//
// specifically, that the `break` line is hit.
//

#include "incomplete_type.h"

extern points_t pts;                    /* declared, never defined */

int first_x( void ) {
  return pts->x;                        /* the array decays to a pointer */
}
