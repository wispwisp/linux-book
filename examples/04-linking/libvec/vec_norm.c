#include <math.h>
#include "vec.h"

/* Depends on another member of the archive (vec_dot.o) and on libm. */
double vec_norm(const double *a, int n)
{
	return sqrt(vec_dot(a, a, n));
}
