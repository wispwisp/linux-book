/* A library with a global variable: how code reaches its own data. */
int counter;

int counter_next(void)
{
	return ++counter;
}
