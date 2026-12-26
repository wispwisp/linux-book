/* vercmp: compare two Debian package versions the way dpkg does.
 * Usage: vercmp VERSION1 VERSION2   ->  prints "<", "=" or ">" */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct version {
	unsigned long epoch;
	char *upstream;
	const char *revision;
};

/* "[epoch:]upstream[-revision]": the revision starts after the LAST '-'. */
static void parse(const char *s, struct version *v)
{
	const char *colon = strchr(s, ':');
	char *dash;

	v->epoch = colon ? strtoul(s, NULL, 10) : 0;
	v->upstream = strdup(colon ? colon + 1 : s);
	dash = strrchr(v->upstream, '-');
	if (dash) {
		*dash = '\0';
		v->revision = dash + 1;
	} else {
		v->revision = "";	/* no revision is the same as "0" */
	}
}

// ANCHOR: order
/* Weight of a character in the non-digit part of a version:
 * '~' sorts before everything, even before the end of the string;
 * then the end of the string (and digits, which end the non-digit part);
 * then letters; then all other characters ('+', '.', '-' ...). */
static int order(int c)
{
	if (isdigit(c))
		return 0;
	if (isalpha(c))
		return c;
	if (c == '~')
		return -1;
	if (c)
		return c + 256;
	return 0;
}
// ANCHOR_END: order

// ANCHOR: verrevcmp
/* Compare alternating non-digit and digit parts, left to right. */
static int verrevcmp(const char *a, const char *b)
{
	while (*a || *b) {
		int first_diff = 0;

		/* non-digit part: character by character, using order() */
		while ((*a && !isdigit(*a)) || (*b && !isdigit(*b))) {
			int ac = order(*a), bc = order(*b);

			if (ac != bc)
				return ac - bc;
			a++;
			b++;
		}
		/* digit part: as numbers; skip leading zeros, longer is bigger */
		while (*a == '0')
			a++;
		while (*b == '0')
			b++;
		while (isdigit(*a) && isdigit(*b)) {
			if (!first_diff)
				first_diff = *a - *b;
			a++;
			b++;
		}
		if (isdigit(*a))
			return 1;
		if (isdigit(*b))
			return -1;
		if (first_diff)
			return first_diff;
	}
	return 0;
}
// ANCHOR_END: verrevcmp

int main(int argc, char **argv)
{
	struct version a, b;
	int r;

	if (argc != 3) {
		fprintf(stderr, "usage: vercmp VERSION1 VERSION2\n");
		return 2;
	}
	parse(argv[1], &a);
	parse(argv[2], &b);
	if (a.epoch != b.epoch)
		r = a.epoch > b.epoch ? 1 : -1;
	else if ((r = verrevcmp(a.upstream, b.upstream)) == 0)
		r = verrevcmp(a.revision, b.revision);
	printf("%s %s %s\n", argv[1], r < 0 ? "<" : r > 0 ? ">" : "=", argv[2]);
	free(a.upstream);
	free(b.upstream);
	return 0;
}
