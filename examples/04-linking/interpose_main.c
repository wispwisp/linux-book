/* Two libraries define greet(): which one wins, and in what order do
 * constructors and destructors run? */
#include <stdio.h>

void greet(void);
void second_calls_greet(void);

__attribute__((constructor)) static void main_init(void)
{
	puts("constructor of the program");
}

int main(void)
{
	puts("main: greet()");
	greet();
	puts("main: second_calls_greet()");
	second_calls_greet();
	return 0;
}
