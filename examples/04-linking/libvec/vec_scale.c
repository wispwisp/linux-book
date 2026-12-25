#include "vec.h"

void vec_scale(double *a, int n, double k)
{
	for (int i = 0; i < n; i++)
		a[i] *= k;
}
