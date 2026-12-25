/* Uses only vec_norm(): see which archive members get linked in. */
#include <stdio.h>
#include "libvec/vec.h"

int main(void)
{
	double v[] = { 3, 4 };

	printf("norm = %g\n", vec_norm(v, 2));
	return 0;
}
