/*
 * buddysim: a user-space model of the kernel buddy allocator.
 * 16 page frames, orders 0..3.  Allocation takes the smallest free block
 * that fits and splits it (like __rmqueue_smallest() + expand());
 * freeing merges a block with its buddy pfn ^ (1 << order) while the
 * buddy is free (like __free_one_page()).
 */
#include <stdio.h>
#include <string.h>

#define NR_PAGES	16
#define MAX_ORDER	3
#define NR_ORDERS	(MAX_ORDER + 1)

static int free_list[NR_ORDERS][NR_PAGES];	/* pfns, index 0 = list head */
static int nr_free[NR_ORDERS];
static int free_order[NR_PAGES];		/* order if pfn heads a free block, else -1 */

static void list_add(int pfn, int order)
{
	memmove(&free_list[order][1], &free_list[order][0],
		nr_free[order] * sizeof(int));
	free_list[order][0] = pfn;
	nr_free[order]++;
	free_order[pfn] = order;
}

static void list_del(int pfn, int order)
{
	for (int i = 0; i < nr_free[order]; i++)
		if (free_list[order][i] == pfn) {
			memmove(&free_list[order][i], &free_list[order][i + 1],
				(nr_free[order] - i - 1) * sizeof(int));
			nr_free[order]--;
			free_order[pfn] = -1;
			return;
		}
}

static void show(void)
{
	for (int o = 0; o < NR_ORDERS; o++) {
		printf("    order %d:", o);
		for (int i = 0; i < nr_free[o]; i++)
			printf(" %d", free_list[o][i]);
		printf("\n");
	}
}

// ANCHOR: algo
static int alloc_pages(int order)
{
	printf("alloc order %d\n", order);
	for (int cur = order; cur < NR_ORDERS; cur++) {
		if (!nr_free[cur])
			continue;
		int pfn = free_list[cur][0];

		list_del(pfn, cur);
		/* expand(): give the upper halves back, one order at a time */
		while (cur > order) {
			cur--;
			int half = pfn + (1 << cur);

			printf("  split: %d..%d stays, %d..%d -> order %d list\n",
			       pfn, half - 1, half, half + (1 << cur) - 1, cur);
			list_add(half, cur);
		}
		printf("  got pfn %d\n", pfn);
		show();
		return pfn;
	}
	printf("  no memory\n");
	return -1;
}

static void free_pages(int pfn, int order)
{
	printf("free pfn %d order %d\n", pfn, order);
	while (order < MAX_ORDER) {
		int buddy = pfn ^ (1 << order);

		if (free_order[buddy] != order) {
			printf("  buddy %d is busy, stop\n", buddy);
			break;
		}
		list_del(buddy, order);
		printf("  merge with buddy %d -> block %d, order %d\n",
		       buddy, pfn & buddy, order + 1);
		pfn &= buddy;
		order++;
	}
	list_add(pfn, order);
	show();
}
// ANCHOR_END: algo

int main(void)
{
	memset(free_order, -1, sizeof(free_order));
	list_add(8, MAX_ORDER);
	list_add(0, MAX_ORDER);
	printf("initial state\n");
	show();

	int a = alloc_pages(0);
	int b = alloc_pages(0);
	int c = alloc_pages(1);
	free_pages(a, 0);
	free_pages(c, 1);
	free_pages(b, 0);
	return 0;
}
