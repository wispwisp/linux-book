/* A plugin: print the text in upper case. */
#include <ctype.h>
#include <stdio.h>
#include "plugin.h"

const char plugin_name[] = "upper";

void plugin_run(const char *text)
{
	for (const char *p = text; *p; p++)
		putchar(toupper((unsigned char)*p));
	putchar('\n');
	host_log("upper: done");
}
