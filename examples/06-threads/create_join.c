// The smallest pthread program: one thread, one join. Run it under strace -f.
#include <pthread.h>
#include <stdio.h>

static void *worker(void *arg)
{
	return (char *)arg + 1;
}

int main(void)
{
	pthread_t t;
	void *ret;
	if (pthread_create(&t, NULL, worker, (void *)41) != 0)
		return 1;
	pthread_join(t, &ret);
	printf("joined, result %ld\n", (long)ret);
	return 0;
}
