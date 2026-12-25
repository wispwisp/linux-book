// SPDX-License-Identifier: GPL-2.0
/*
 * ptwalk: walk the page tables of a process for one virtual address and
 * print every level to the kernel log.
 *
 *   insmod ptwalk.ko pid=<pid> addr=<hex address>
 */
#include <linux/module.h>
#include <linux/mm.h>
#include <linux/pid.h>
#include <linux/sched/mm.h>
#include <linux/pgtable.h>

static int pid;
static unsigned long addr;
module_param(pid, int, 0444);
module_param(addr, ulong, 0444);
MODULE_PARM_DESC(pid, "target process");
MODULE_PARM_DESC(addr, "virtual address in the target process");

/* Decode the x86 flag bits that matter for this chapter. */
static void show(const char *lvl, unsigned long idx, unsigned long val)
{
	pr_info("ptwalk: %-3s[%3lu] = %016lx %s%s%s%s%s%s%s\n", lvl, idx, val,
		val & _PAGE_PRESENT ? "P " : "- ",
		val & _PAGE_RW ? "RW " : "RO ",
		val & _PAGE_USER ? "U " : "K ",
		val & _PAGE_ACCESSED ? "A " : "",
		val & _PAGE_DIRTY ? "D " : "",
		val & _PAGE_PSE ? "PS " : "",
		val & _PAGE_NX ? "NX" : "");
}

static void walk(struct mm_struct *mm, unsigned long va)
{
	pgd_t *pgd;
	p4d_t *p4d;
	pud_t *pud;
	pmd_t *pmd;
	pte_t *pte;

	pr_info("ptwalk: pid %d addr %016lx, mm->pgd at %px (phys %llx)\n",
		pid, va, mm->pgd, (unsigned long long)__pa(mm->pgd));

	pgd = pgd_offset(mm, va);
	show("pgd", pgd_index(va), pgd_val(*pgd));
	if (pgd_none(*pgd))
		return;

	p4d = p4d_offset(pgd, va);		/* folded on 4-level paging */
	if (pgtable_l5_enabled())
		show("p4d", p4d_index(va), p4d_val(*p4d));
	if (p4d_none(*p4d))
		return;

	pud = pud_offset(p4d, va);
	show("pud", pud_index(va), pud_val(*pud));
	if (pud_none(*pud) || pud_leaf(*pud))
		return;

	pmd = pmd_offset(pud, va);
	show("pmd", pmd_index(va), pmd_val(*pmd));
	if (pmd_none(*pmd) || pmd_leaf(*pmd))
		return;

	/* no HIGHPTE on x86-64: the PTE table is reachable via the direct map */
	pte = pte_offset_kernel(pmd, va);
	show("pte", pte_index(va), pte_val(ptep_get(pte)));
	if (pte_present(ptep_get(pte)))
		pr_info("ptwalk: pfn %lx, phys addr %llx\n", pte_pfn(ptep_get(pte)),
			((unsigned long long)pte_pfn(ptep_get(pte)) << PAGE_SHIFT) |
			(va & ~PAGE_MASK));
}

static int __init ptwalk_init(void)
{
	struct task_struct *task;
	struct mm_struct *mm;

	rcu_read_lock();	/* find_vpid() must be called under RCU */
	task = get_pid_task(find_vpid(pid), PIDTYPE_PID);
	rcu_read_unlock();
	if (!task)
		return -ESRCH;
	mm = get_task_mm(task);
	put_task_struct(task);
	if (!mm)
		return -EINVAL;

	mmap_read_lock(mm);	/* keeps page tables from being freed */
	walk(mm, addr);
	mmap_read_unlock(mm);
	mmput(mm);
	return 0;
}

static void __exit ptwalk_exit(void)
{
}

module_init(ptwalk_init);
module_exit(ptwalk_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Print the page table walk for one address");
