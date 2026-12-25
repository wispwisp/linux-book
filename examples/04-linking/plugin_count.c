/* A plugin: count the characters of the text. */
#include <stdio.h>
#include <string.h>
#include "plugin.h"

const char plugin_name[] = "count";

void plugin_run(const char *text)
{
	printf("%zu characters\n", strlen(text));
	host_log("count: done");
}
