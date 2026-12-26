// multshift: compute the mult/shift pair the kernel would choose for a
// clocksource of a given frequency and counter width. The loop is the
// same as clocks_calc_mult_shift() in kernel/time/clocksource.c.
//
//   multshift [NAME FREQ_HZ MASK_BITS]...
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define NSEC_PER_SEC 1000000000ULL

// ANCHOR: calc
static void calc_mult_shift(uint32_t *mult, uint32_t *shift, uint32_t from,
			    uint32_t to, uint32_t maxsec)
{
	uint64_t tmp;
	uint32_t sft, sftacc = 32;

	// Bits needed to hold maxsec worth of cycles limit the multiplier.
	tmp = ((uint64_t)maxsec * from) >> 32;
	while (tmp) {
		tmp >>= 1;
		sftacc--;
	}
	// Largest shift whose multiplier still fits.
	for (sft = 32; sft > 0; sft--) {
		tmp = (uint64_t)to << sft;
		tmp += from / 2;
		tmp /= from;
		if ((tmp >> sftacc) == 0)
			break;
	}
	*mult = tmp;
	*shift = sft;
}
// ANCHOR_END: calc

static void show(const char *name, uint32_t freq, unsigned bits)
{
	uint64_t mask = bits == 64 ? ~0ULL : (1ULL << bits) - 1;
	uint64_t sec = mask / freq;
	uint32_t mult, shift;

	// Same limit as __clocksource_update_freq_scale(): wide counters
	// are converted over at most 10 minutes.
	if (!sec)
		sec = 1;
	else if (sec > 600 && mask > UINT32_MAX)
		sec = 600;
	calc_mult_shift(&mult, &shift, freq, NSEC_PER_SEC, sec);

	double exact = (double)NSEC_PER_SEC / freq;	// ns per cycle
	double used = (double)mult / (1ULL << shift);
	printf("%-8s %10u Hz %2u bit  wrap %9.1f s  mult %10u  shift %2u  "
	       "ns/cycle %.6f  error %+.3f ppm\n",
	       name, freq, bits, (double)mask / freq, mult, shift, used,
	       (used - exact) / exact * 1e6);
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		for (int i = 1; i + 2 < argc; i += 3)
			show(argv[i], strtoul(argv[i + 1], NULL, 0), atoi(argv[i + 2]));
		return 0;
	}
	show("tsc", 2370000000u, 64);
	show("hpet", 14318180, 32);
	show("acpi_pm", 3579545, 24);
	return 0;
}
