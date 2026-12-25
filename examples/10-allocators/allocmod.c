// SPDX-License-Identifier: GPL-2.0
/*
 * allocmod: call every kernel allocator from this chapter once and print
 * what came back: pages from the buddy allocator, objects from a private
 * slab cache, kmalloc() size classes and a vmalloc() buffer.
 *
 *   insmod allocmod.ko [nomerge=1]; dmesg | grep allocmod; rmmod allocmod
 */
#include <linux/module.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>

struct demo_obj {
	char payload[200];
};

static void demo_pages(void)
{
	for (unsigned int order = 0; order <= 3; order += 3) {
		struct page *page = alloc_pages(GFP_KERNEL, order);

		if (!page)
			continue;
		pr_info("allocmod: alloc_pages(order=%u): pfn %#lx, zone %s, va %px\n",
			order, page_to_pfn(page), page_zone(page)->name,
			page_address(page));
		__free_pages(page, order);
	}
}

static bool nomerge;
module_param(nomerge, bool, 0444);
MODULE_PARM_DESC(nomerge, "create demo_obj with SLAB_NO_MERGE");

static struct kmem_cache *cache;	/* lives until rmmod */
static void *obj[4];

static int demo_cache(void)
{
	/* NULL args: default alignment, no constructor */
	cache = kmem_cache_create("demo_obj", sizeof(struct demo_obj), NULL,
				  SLAB_HWCACHE_ALIGN | (nomerge ? SLAB_NO_MERGE : 0));
	if (!cache)
		return -ENOMEM;
	pr_info("allocmod: cache demo_obj: sizeof %zu, object_size %u\n",
		sizeof(struct demo_obj), kmem_cache_size(cache));
	for (int i = 0; i < 4; i++) {
		obj[i] = kmem_cache_alloc(cache, GFP_KERNEL);
		pr_info("allocmod:   obj[%d] = %px, pfn %#lx\n", i, obj[i],
			obj[i] ? page_to_pfn(virt_to_page(obj[i])) : 0);
	}
	return 0;
}

// ANCHOR: kmalloc
static void demo_kmalloc(void)
{
	static const size_t sizes[] = { 1, 8, 9, 64, 65, 100, 200, 3000, 9000 };

	for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
		void *p = kmalloc(sizes[i], GFP_KERNEL);

		if (!p)
			continue;
		pr_info("allocmod: kmalloc(%5zu) = %px  ksize %5zu  %s\n",
			sizes[i], p, ksize(p),
			PageSlab(virt_to_page(p)) ? "slab" : "pages");
		kfree(p);
	}
}
// ANCHOR_END: kmalloc

static void demo_vmalloc(void)
{
	char *buf = vmalloc(1 << 20);

	if (!buf)
		return;
	pr_info("allocmod: vmalloc(1 MiB) = %px, is_vmalloc_addr %d\n", buf,
		is_vmalloc_addr(buf));
	for (int i = 0; i < 4; i++)
		pr_info("allocmod:   page %d -> pfn %#lx\n", i,
			vmalloc_to_pfn(buf + i * PAGE_SIZE));
	vfree(buf);
}

static int __init allocmod_init(void)
{
	demo_pages();
	demo_kmalloc();
	demo_vmalloc();
	return demo_cache();
}

static void __exit allocmod_exit(void)
{
	for (int i = 0; i < 4; i++)
		if (obj[i])
			kmem_cache_free(cache, obj[i]);
	kmem_cache_destroy(cache);
	pr_info("allocmod: unloaded\n");
}

module_init(allocmod_init);
module_exit(allocmod_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Kernel allocators demo");
