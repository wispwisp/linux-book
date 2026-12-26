/* greet: a tiny program that the chapter packages as .deb, .rpm and .apk.
 * It reads a greeting from a configuration file (a "conffile" for dpkg,
 * a %config file for rpm) and can wait, so that we can upgrade the package
 * while the program is running and look at /proc/<pid>/maps. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef GREET_VERSION
#define GREET_VERSION "0"
#endif
#ifndef SYSCONFDIR
#define SYSCONFDIR "/etc"
#endif

int main(int argc, char **argv)
{
	const char *conf = getenv("GREET_CONF");
	char line[256] = "Hello";
	FILE *f;

	if (argc > 1 && strcmp(argv[1], "--version") == 0) {
		printf("greet %s\n", GREET_VERSION);
		return 0;
	}
	if (!conf)
		conf = SYSCONFDIR "/greet.conf";
	f = fopen(conf, "r");
	if (f) {
		if (fgets(line, sizeof(line), f))
			line[strcspn(line, "\n")] = '\0';
		fclose(f);
	}
	printf("%s, world! (greet %s)\n", line, GREET_VERSION);
	fflush(stdout);
	/* "--wait": keep running until stdin is closed */
	if (argc > 1 && strcmp(argv[1], "--wait") == 0)
		while (getchar() != EOF)
			;
	return 0;
}
