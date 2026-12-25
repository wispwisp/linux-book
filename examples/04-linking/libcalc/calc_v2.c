/* libcalc 2.0: calc() changed its meaning, the old one is kept for old programs. */

// ANCHOR: versions
/* Old behaviour, only for programs linked against 1.0. */
__attribute__((symver("calc@CALC_1.0")))
int calc_v1(int x)
{
	return x * 2;
}

/* New behaviour, the default (@@) for everything linked from now on. */
__attribute__((symver("calc@@CALC_2.0")))
int calc_v2(int x)
{
	return x * 3;
}
// ANCHOR_END: versions
