// One thread-local variable and a function that reads it.
// Compiled with different -ftls-model options to compare the generated code.
__thread int lib_counter = 7;

int get_counter(void)
{
	return lib_counter;
}
