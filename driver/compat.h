#ifndef MYDRIVER_COMPAT_H
#define MYDRIVER_COMPAT_H

#include <linux/version.h>
#include <linux/mm.h>
#include <linux/highmem.h>
#include <linux/sched/mm.h>

static inline void compat_mmap_read_lock(struct mm_struct *mm)
{
	mmap_read_lock(mm);
}

static inline void compat_mmap_read_unlock(struct mm_struct *mm)
{
	mmap_read_unlock(mm);
}

static inline int compat_gup_remote(struct mm_struct *mm, unsigned long addr,
				    unsigned long nr_pages, unsigned int gup_flags,
				    struct page **pages)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 5, 0)
	return get_user_pages_remote(mm, addr, nr_pages, gup_flags, pages, NULL);
#else
	return get_user_pages_remote(mm, addr, nr_pages, gup_flags, pages, NULL, NULL);
#endif
}

static inline void *compat_kmap_page(struct page *page)
{
	return kmap_local_page(page);
}

static inline void compat_kunmap_page(void *addr)
{
	kunmap_local(addr);
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0)
#define COMPAT_FOR_EACH_VMA(mm, vmi, vma) \
	for (vma = find_vma(mm, 0); vma; vma = find_vma(mm, vma->vm_end))
#else
#define COMPAT_FOR_EACH_VMA(mm, vmi, vma) \
	for (vma = mm->mmap; vma; vma = vma->vm_next)
#endif

#endif
