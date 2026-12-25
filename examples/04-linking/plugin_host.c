/* Load plugins given on the command line with dlopen() and run them. */
#include <dlfcn.h>
#include <stdio.h>
#include "plugin.h"

/* Called back by plugins: the executable must export it (-rdynamic). */
void host_log(const char *msg)
{
	printf("[host] %s\n", msg);
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);       /* keep stdout and stderr in order */
	for (int i = 1; i < argc; i++) {
		// ANCHOR: load
		void *h = dlopen(argv[i], RTLD_NOW | RTLD_LOCAL);
		if (!h) {
			fprintf(stderr, "dlopen: %s\n", dlerror());
			continue;
		}
		const char *name = dlsym(h, "plugin_name");
		void (*run)(const char *) = (void (*)(const char *))dlsym(h, "plugin_run");
		if (!name || !run) {
			fprintf(stderr, "dlsym: %s\n", dlerror());
			dlclose(h);
			continue;
		}
		printf("loaded plugin '%s' from %s, plugin_run at %p\n", name, argv[i], (void *)run);
		run("hello, plugins");
		dlclose(h);
		// ANCHOR_END: load
	}
	return 0;
}
