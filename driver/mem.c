#include <linux/pid.h>
#include <linux/sched.h>
#include <linux/sched/task.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include "compat.h"
#include "internal.h"

#define RW_BOUNCE_CHUNK 65536U

static struct mm_struct *acquire_target_mm(pid_t pid_nr)
{
	struct pid *pid;
	struct task_struct *task;
	struct mm_struct *mm;

	if (pid_nr <= 0)
		return NULL;

	pid = find_get_pid(pid_nr);
	if (!pid)
		return NULL;

	task = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!task)
		return NULL;

	mm = get_task_mm(task);
	put_task_struct(task);
	return mm;
}

static int rw_mm_kernel_buf(struct mm_struct *mm, u64 remote_addr, void *kbuf,
			    size_t len, bool write)
{
	size_t done = 0;
	unsigned int gup_flags = write ? (FOLL_WRITE | FOLL_FORCE) : FOLL_FORCE;

	while (done < len) {
		unsigned long va = (unsigned long)(remote_addr + done);
		unsigned long page_off = va & (PAGE_SIZE - 1);
		size_t chunk = min_t(size_t, len - done, PAGE_SIZE - page_off);
		struct page *page = NULL;
		void *mapped;
		int nr;

		compat_mmap_read_lock(mm);
		nr = compat_gup_remote(mm, va & PAGE_MASK, 1, gup_flags, &page);
		compat_mmap_read_unlock(mm);

		if (nr != 1 || !page)
			return -EFAULT;

		mapped = compat_kmap_page(page);
		if (write) {
			memcpy((u8 *)mapped + page_off, (const u8 *)kbuf + done, chunk);
			set_page_dirty_lock(page);
		} else {
			memcpy((u8 *)kbuf + done, (const u8 *)mapped + page_off, chunk);
		}
		compat_kunmap_page(mapped);
		put_page(page);

		done += chunk;
	}

	return 0;
}

static int rw_mm_user_buf(struct mm_struct *mm, u64 remote_addr,
			  void __user *user_buf, u64 size, bool write,
			  void *bounce, size_t bounce_cap)
{
	u64 done = 0;

	if (remote_addr + size < remote_addr)
		return -EINVAL;

	while (done < size) {
		size_t chunk = min_t(u64, size - done, bounce_cap);
		int ret;

		if (write) {
			if (copy_from_user(bounce, (const u8 __user *)user_buf + done, chunk))
				return -EFAULT;
		}

		ret = rw_mm_kernel_buf(mm, remote_addr + done, bounce, chunk, write);
		if (ret)
			return ret;

		if (!write) {
			if (copy_to_user((u8 __user *)user_buf + done, bounce, chunk))
				return -EFAULT;
		}

		done += chunk;
	}

	return 0;
}

int mydriver_rw_single(struct mydriver_rw_req *req)
{
	struct mm_struct *mm;
	void *bounce;
	int ret;

	if (req->pid <= 0 || req->size == 0 || req->size > MYDRIVER_MAX_SINGLE_SIZE)
		return -EINVAL;
	if (!req->addr || !req->buf_ptr)
		return -EINVAL;

	mm = acquire_target_mm(req->pid);
	if (!mm)
		return -ESRCH;

	bounce = kmalloc(RW_BOUNCE_CHUNK, GFP_KERNEL);
	if (!bounce) {
		mmput(mm);
		return -ENOMEM;
	}

	ret = rw_mm_user_buf(mm, req->addr, (void __user *)(unsigned long)req->buf_ptr,
			     req->size, req->write != 0, bounce, RW_BOUNCE_CHUNK);

	kfree(bounce);
	mmput(mm);
	return ret;
}

int mydriver_rw_batch(struct mydriver_batch_req *req)
{
	struct mm_struct *mm;
	struct mydriver_batch_entry *entries;
	void *bounce;
	u64 total_bytes = 0;
	u32 i;
	size_t entries_bytes;

	if (req->pid <= 0 || req->count == 0 || req->count > MYDRIVER_MAX_BATCH_COUNT)
		return -EINVAL;
	if (!req->entries_ptr)
		return -EINVAL;

	entries_bytes = (size_t)req->count * sizeof(*entries);
	entries = kvmalloc(entries_bytes, GFP_KERNEL);
	if (!entries)
		return -ENOMEM;

	if (copy_from_user(entries, (const void __user *)(unsigned long)req->entries_ptr,
			   entries_bytes)) {
		kvfree(entries);
		return -EFAULT;
	}

	for (i = 0; i < req->count; i++) {
		if (entries[i].size > MYDRIVER_MAX_SINGLE_SIZE ||
		    total_bytes + entries[i].size < total_bytes ||
		    total_bytes + entries[i].size > MYDRIVER_MAX_BATCH_BYTES) {
			kvfree(entries);
			return -EINVAL;
		}
		total_bytes += entries[i].size;
	}

	mm = acquire_target_mm(req->pid);
	if (!mm) {
		kvfree(entries);
		return -ESRCH;
	}

	bounce = kmalloc(RW_BOUNCE_CHUNK, GFP_KERNEL);
	if (!bounce) {
		mmput(mm);
		kvfree(entries);
		return -ENOMEM;
	}

	req->completed = 0;
	for (i = 0; i < req->count; i++) {
		if (entries[i].size == 0 || !entries[i].addr || !entries[i].buf_ptr) {
			entries[i].status = -EINVAL;
			continue;
		}
		entries[i].status = rw_mm_user_buf(
			mm, entries[i].addr,
			(void __user *)(unsigned long)entries[i].buf_ptr,
			entries[i].size, req->write != 0, bounce, RW_BOUNCE_CHUNK);
		if (entries[i].status == 0)
			req->completed++;
	}

	kfree(bounce);
	mmput(mm);

	if (copy_to_user((void __user *)(unsigned long)req->entries_ptr,
			 entries, entries_bytes)) {
		kvfree(entries);
		return -EFAULT;
	}

	kvfree(entries);
	return 0;
}

int mydriver_v2p_batch(struct mydriver_v2p_req *req)
{
	struct mm_struct *mm;
	struct mydriver_v2p_entry *entries;
	size_t bytes;
	u32 i;

	if (req->pid <= 0 || req->count == 0 || req->count > MYDRIVER_MAX_V2P_COUNT)
		return -EINVAL;
	if (!req->entries_ptr)
		return -EINVAL;

	bytes = (size_t)req->count * sizeof(*entries);
	entries = kvmalloc(bytes, GFP_KERNEL);
	if (!entries)
		return -ENOMEM;

	if (copy_from_user(entries, (const void __user *)(unsigned long)req->entries_ptr, bytes)) {
		kvfree(entries);
		return -EFAULT;
	}

	mm = acquire_target_mm(req->pid);
	if (!mm) {
		kvfree(entries);
		return -ESRCH;
	}

	compat_mmap_read_lock(mm);
	for (i = 0; i < req->count; i++) {
		struct page *page = NULL;
		unsigned long va = (unsigned long)entries[i].va;
		int nr;

		entries[i].pa = 0;
		entries[i].flags = 0;
		if (!va)
			continue;

		nr = compat_gup_remote(mm, va & PAGE_MASK, 1, 0, &page);
		if (nr == 1 && page) {
			entries[i].pa = (u64)page_to_phys(page) | (va & (PAGE_SIZE - 1));
			entries[i].flags = 1;
			put_page(page);
		}
	}
	compat_mmap_read_unlock(mm);
	mmput(mm);

	if (copy_to_user((void __user *)(unsigned long)req->entries_ptr, entries, bytes)) {
		kvfree(entries);
		return -EFAULT;
	}

	kvfree(entries);
	return 0;
}

int mydriver_read_chain(struct mydriver_chain_req *req)
{
	struct mm_struct *mm;
	struct mydriver_chain_desc *chains;
	s64 *offsets;
	u8 *data;
	size_t chains_sz, offsets_sz;
	u32 i;

	if (req->pid <= 0 || req->chain_count == 0 || req->chain_count > MYDRIVER_MAX_CHAIN_COUNT)
		return -EINVAL;
	if (req->offset_count > MYDRIVER_MAX_CHAIN_OFFSETS)
		return -EINVAL;
	if (req->data_size == 0 || req->data_size > MYDRIVER_MAX_CHAIN_BYTES)
		return -EINVAL;
	if (!req->chains_ptr || !req->data_ptr)
		return -EINVAL;
	if (req->offset_count > 0 && !req->offsets_ptr)
		return -EINVAL;

	chains_sz = (size_t)req->chain_count * sizeof(*chains);
	offsets_sz = (size_t)req->offset_count * sizeof(*offsets);

	chains = kvmalloc(chains_sz, GFP_KERNEL);
	if (!chains)
		return -ENOMEM;

	offsets = offsets_sz ? kvmalloc(offsets_sz, GFP_KERNEL) : NULL;
	if (offsets_sz && !offsets) {
		kvfree(chains);
		return -ENOMEM;
	}

	data = kvzalloc((size_t)req->data_size, GFP_KERNEL);
	if (!data) {
		kvfree(offsets);
		kvfree(chains);
		return -ENOMEM;
	}

	if (copy_from_user(chains, (const void __user *)(unsigned long)req->chains_ptr, chains_sz) ||
	    (offsets_sz && copy_from_user(offsets, (const void __user *)(unsigned long)req->offsets_ptr, offsets_sz))) {
		kvfree(data);
		kvfree(offsets);
		kvfree(chains);
		return -EFAULT;
	}

	mm = acquire_target_mm(req->pid);
	if (!mm) {
		kvfree(data);
		kvfree(offsets);
		kvfree(chains);
		return -ESRCH;
	}

	for (i = 0; i < req->chain_count; i++) {
		u64 addr = chains[i].base_addr;
		u32 ptr_sz = chains[i].ptr_size ? chains[i].ptr_size : 8;
		u32 j;
		int err = 0;

		if ((ptr_sz != 4 && ptr_sz != 8) ||
		    chains[i].offset_index > req->offset_count ||
		    chains[i].offset_count > req->offset_count - chains[i].offset_index ||
		    chains[i].read_size == 0 ||
		    chains[i].out_offset > req->data_size ||
		    chains[i].read_size > req->data_size - chains[i].out_offset) {
			chains[i].status = -EINVAL;
			continue;
		}

		for (j = 0; j < chains[i].offset_count; j++) {
			u64 ptr_val = 0;
			s64 off = offsets[chains[i].offset_index + j];

			err = rw_mm_kernel_buf(mm, addr, &ptr_val, ptr_sz, false);
			if (err)
				break;
			if (!ptr_val) {
				err = -EFAULT;
				break;
			}
			addr = (u64)((s64)ptr_val + off);
		}

		if (!err)
			err = rw_mm_kernel_buf(mm, addr, data + chains[i].out_offset,
					       chains[i].read_size, false);
		chains[i].status = err;
	}

	mmput(mm);

	if (copy_to_user((void __user *)(unsigned long)req->chains_ptr, chains, chains_sz) ||
	    copy_to_user((void __user *)(unsigned long)req->data_ptr, data, (size_t)req->data_size)) {
		kvfree(data);
		kvfree(offsets);
		kvfree(chains);
		return -EFAULT;
	}

	kvfree(data);
	kvfree(offsets);
	kvfree(chains);
	return 0;
}

static bool vma_matches_filter(unsigned long vm_flags, u32 filter)
{
	switch (filter) {
	case MYDRIVER_REGION_FILTER_ALL:
		return true;
	case MYDRIVER_REGION_FILTER_READ:
		return (vm_flags & VM_READ) != 0;
	case MYDRIVER_REGION_FILTER_EXEC:
		return (vm_flags & VM_EXEC) != 0;
	case MYDRIVER_REGION_FILTER_RW:
		return (vm_flags & (VM_READ | VM_WRITE)) == (VM_READ | VM_WRITE);
	default:
		return false;
	}
}

int mydriver_enum_regions(struct mydriver_enum_regions_req *req)
{
	struct mm_struct *mm;
	struct vm_area_struct *vma;
	struct mydriver_region_entry *entries;
	u32 count = 0;
	u64 end_limit;

	if (req->pid <= 0 || req->filter > MYDRIVER_REGION_FILTER_RW)
		return -EINVAL;
	if (req->max_entries == 0 || req->max_entries > MYDRIVER_MAX_REGION_COUNT)
		return -EINVAL;
	if (!req->entries_ptr)
		return -EINVAL;

	entries = kvmalloc((size_t)req->max_entries * sizeof(*entries), GFP_KERNEL);
	if (!entries)
		return -ENOMEM;

	mm = acquire_target_mm(req->pid);
	if (!mm) {
		kvfree(entries);
		return -ESRCH;
	}

	end_limit = req->end_va ? req->end_va : TASK_SIZE_MAX;

	compat_mmap_read_lock(mm);
	{
		struct vm_area_struct *vmi = NULL;
		(void)vmi;
		COMPAT_FOR_EACH_VMA(mm, vmi, vma) {
			u64 s = max_t(u64, vma->vm_start, req->start_va);
			u64 e = min_t(u64, vma->vm_end, end_limit);
			u64 flags = 0;

			if (s >= e)
				continue;
			if (!vma_matches_filter(vma->vm_flags, req->filter))
				continue;
			if (vma->vm_flags & VM_READ)
				flags |= MYDRIVER_PROT_READ;
			if (vma->vm_flags & VM_WRITE)
				flags |= MYDRIVER_PROT_WRITE;
			if (vma->vm_flags & VM_EXEC)
				flags |= MYDRIVER_PROT_EXEC;

			entries[count].start = s;
			entries[count].end = e;
			entries[count].flags = flags;
			count++;
			if (count >= req->max_entries)
				break;
		}
	}
	compat_mmap_read_unlock(mm);
	mmput(mm);

	req->out_count = count;
	if (count > 0 && copy_to_user((void __user *)(unsigned long)req->entries_ptr,
				      entries, (size_t)count * sizeof(*entries))) {
		kvfree(entries);
		return -EFAULT;
	}

	kvfree(entries);
	return 0;
}

static bool pattern_match(const u8 *buf, const u8 *pat, const u8 *mask, u32 len)
{
	u32 i;

	for (i = 0; i < len; i++) {
		if (mask && mask[i] == 0)
			continue;
		if (buf[i] != pat[i])
			return false;
	}
	return true;
}

int mydriver_scan(struct mydriver_scan_req *req)
{
	struct mm_struct *mm;
	struct vm_area_struct *vma;
	u8 pat[MYDRIVER_MAX_SCAN_PATTERN];
	u8 mask[MYDRIVER_MAX_SCAN_PATTERN];
	bool has_mask = req->mask_ptr != 0;
	u64 *results;
	u8 *chunk;
	u32 found = 0;
	u64 cur_va;
	u64 end_limit;

	if (req->pid <= 0 || req->pattern_len == 0 || req->pattern_len > MYDRIVER_MAX_SCAN_PATTERN)
		return -EINVAL;
	if (req->max_results == 0 || req->max_results > MYDRIVER_MAX_SCAN_RESULTS)
		return -EINVAL;
	if (!req->pattern_ptr || !req->results_ptr)
		return -EINVAL;

	if (copy_from_user(pat, (const void __user *)(unsigned long)req->pattern_ptr, req->pattern_len))
		return -EFAULT;
	if (has_mask && copy_from_user(mask, (const void __user *)(unsigned long)req->mask_ptr, req->pattern_len))
		return -EFAULT;

	results = kvmalloc((size_t)req->max_results * sizeof(u64), GFP_KERNEL);
	chunk = kmalloc(RW_BOUNCE_CHUNK + MYDRIVER_MAX_SCAN_PATTERN, GFP_KERNEL);
	if (!results || !chunk) {
		kfree(chunk);
		kvfree(results);
		return -ENOMEM;
	}

	mm = acquire_target_mm(req->pid);
	if (!mm) {
		kfree(chunk);
		kvfree(results);
		return -ESRCH;
	}

	end_limit = req->end_va ? req->end_va : TASK_SIZE_MAX;
	cur_va = req->start_va;

	while (cur_va < end_limit && found < req->max_results) {
		u64 reg_start = 0, reg_end = 0;
		u64 pos;

		compat_mmap_read_lock(mm);
		vma = find_vma(mm, cur_va);
		while (vma && (!(vma->vm_flags & VM_READ) || vma->vm_end <= cur_va))
			vma = find_vma(mm, vma->vm_end);
		if (vma && vma->vm_start < end_limit) {
			reg_start = max_t(u64, vma->vm_start, cur_va);
			reg_end = min_t(u64, vma->vm_end, end_limit);
		}
		compat_mmap_read_unlock(mm);

		if (!reg_end || reg_start >= reg_end)
			break;

		pos = reg_start;
		while (pos + req->pattern_len <= reg_end && found < req->max_results) {
			size_t span = min_t(u64, reg_end - pos, RW_BOUNCE_CHUNK);
			size_t limit;
			size_t i;

			if (span < req->pattern_len)
				break;
			if (rw_mm_kernel_buf(mm, pos, chunk, span, false) == 0) {
				limit = span - req->pattern_len;
				for (i = 0; i <= limit && found < req->max_results; i++) {
					if (pattern_match(chunk + i, pat, has_mask ? mask : NULL,
							  req->pattern_len))
						results[found++] = pos + i;
				}
			}
			if (span <= req->pattern_len - 1)
				break;
			pos += span - (req->pattern_len - 1);
		}

		cur_va = reg_end;
	}

	mmput(mm);
	kfree(chunk);

	req->out_count = found;
	if (found > 0 && copy_to_user((void __user *)(unsigned long)req->results_ptr,
				      results, (size_t)found * sizeof(u64))) {
		kvfree(results);
		return -EFAULT;
	}

	kvfree(results);
	return 0;
}

int mydriver_scan_refine(struct mydriver_refine_req *req)
{
	struct mm_struct *mm;
	u8 pat[MYDRIVER_MAX_SCAN_PATTERN];
	u8 mask[MYDRIVER_MAX_SCAN_PATTERN];
	u8 sample[MYDRIVER_MAX_SCAN_PATTERN];
	bool has_mask = req->mask_ptr != 0;
	u64 *in_addrs;
	u64 *out_addrs;
	u32 i, found = 0;

	if (req->pid <= 0 || req->pattern_len == 0 || req->pattern_len > MYDRIVER_MAX_SCAN_PATTERN)
		return -EINVAL;
	if (req->in_count == 0 || req->in_count > MYDRIVER_MAX_SCAN_RESULTS)
		return -EINVAL;
	if (!req->pattern_ptr || !req->in_addrs_ptr || !req->out_addrs_ptr)
		return -EINVAL;

	if (copy_from_user(pat, (const void __user *)(unsigned long)req->pattern_ptr, req->pattern_len))
		return -EFAULT;
	if (has_mask && copy_from_user(mask, (const void __user *)(unsigned long)req->mask_ptr, req->pattern_len))
		return -EFAULT;

	in_addrs = kvmalloc((size_t)req->in_count * sizeof(u64), GFP_KERNEL);
	out_addrs = kvmalloc((size_t)req->in_count * sizeof(u64), GFP_KERNEL);
	if (!in_addrs || !out_addrs) {
		kvfree(out_addrs);
		kvfree(in_addrs);
		return -ENOMEM;
	}

	if (copy_from_user(in_addrs, (const void __user *)(unsigned long)req->in_addrs_ptr,
			   (size_t)req->in_count * sizeof(u64))) {
		kvfree(out_addrs);
		kvfree(in_addrs);
		return -EFAULT;
	}

	mm = acquire_target_mm(req->pid);
	if (!mm) {
		kvfree(out_addrs);
		kvfree(in_addrs);
		return -ESRCH;
	}

	for (i = 0; i < req->in_count; i++) {
		if (!in_addrs[i])
			continue;
		if (rw_mm_kernel_buf(mm, in_addrs[i], sample, req->pattern_len, false) == 0 &&
		    pattern_match(sample, pat, has_mask ? mask : NULL, req->pattern_len))
			out_addrs[found++] = in_addrs[i];
	}

	mmput(mm);
	kvfree(in_addrs);

	req->out_count = found;
	if (found > 0 && copy_to_user((void __user *)(unsigned long)req->out_addrs_ptr,
				      out_addrs, (size_t)found * sizeof(u64))) {
		kvfree(out_addrs);
		return -EFAULT;
	}

	kvfree(out_addrs);
	return 0;
}
