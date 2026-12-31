#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/pid.h>
#include <linux/sched/task.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/ktime.h>
#include "internal.h"

#ifdef CONFIG_HAVE_HW_BREAKPOINT
#include <linux/hw_breakpoint.h>
#include <linux/perf_event.h>
#endif

#define MAX_HWBP_TRACKERS 32U
#define HWBP_RING_CAP     256U

struct hwbp_tracker {
	bool in_use;
	u32 id;
	pid_t pid;
	pid_t tid;
	u64 addr;
	u32 override_count;
	struct mydriver_hwbp_override overrides[MYDRIVER_MAX_HWBP_OVERRIDES];
#ifdef CONFIG_HAVE_HW_BREAKPOINT
	struct perf_event *bp;
#endif
};

static DEFINE_MUTEX(g_hwbp_lock);
static DEFINE_SPINLOCK(g_ring_lock);
static struct hwbp_tracker g_trackers[MAX_HWBP_TRACKERS];
static struct mydriver_hwbp_event g_ring[HWBP_RING_CAP];
static u32 g_ring_head;
static u32 g_ring_tail;
static u32 g_next_id = 1;
static u32 g_brps;
static u32 g_wrps;
static int g_hwbp_ready;

static void read_arm64_debug_caps(u32 *brps, u32 *wrps)
{
#ifdef CONFIG_ARM64
	u64 dfr0;

	asm volatile("mrs %0, id_aa64dfr0_el1" : "=r"(dfr0));
	*brps = (u32)(((dfr0 >> 12) & 0xf) + 1);
	*wrps = (u32)(((dfr0 >> 20) & 0xf) + 1);
#else
	*brps = 0;
	*wrps = 0;
#endif
}

#ifdef CONFIG_HAVE_HW_BREAKPOINT
#ifdef CONFIG_ARM64
#include <linux/thread_info.h>

static void apply_fp_override(u32 type, u32 reg, u64 val)
{
	u64 cpacr;
	u32 v32;
	u64 *vp;

	if (reg >= 32)
		return;

	asm volatile("mrs %0, cpacr_el1" : "=r"(cpacr));
	if (((cpacr >> 20) & 3) != 3 || test_thread_flag(TIF_FOREIGN_FPSTATE)) {
		vp = (u64 *)&current->thread.uw.fpsimd_state.vregs[reg];
		if (type == MYDRIVER_OV_FP_S)
			*(u32 *)vp = (u32)val;
		else if (type == MYDRIVER_OV_FP_D)
			vp[0] = val;
		else if (type == MYDRIVER_OV_FPSR)
			vp[1] = val;
		return;
	}

	v32 = (u32)val;
	switch (reg) {
#define CASE_FP(N) \
	case N: \
		if (type == MYDRIVER_OV_FP_S) \
			asm volatile(".arch_extension simd\n\tins v" #N ".s[0], %w0" :: "r"(v32)); \
		else if (type == MYDRIVER_OV_FP_D) \
			asm volatile(".arch_extension simd\n\tins v" #N ".d[0], %0" :: "r"(val)); \
		else \
			asm volatile(".arch_extension simd\n\tins v" #N ".d[1], %0" :: "r"(val)); \
		break
	CASE_FP(0);  CASE_FP(1);  CASE_FP(2);  CASE_FP(3);
	CASE_FP(4);  CASE_FP(5);  CASE_FP(6);  CASE_FP(7);
	CASE_FP(8);  CASE_FP(9);  CASE_FP(10); CASE_FP(11);
	CASE_FP(12); CASE_FP(13); CASE_FP(14); CASE_FP(15);
	CASE_FP(16); CASE_FP(17); CASE_FP(18); CASE_FP(19);
	CASE_FP(20); CASE_FP(21); CASE_FP(22); CASE_FP(23);
	CASE_FP(24); CASE_FP(25); CASE_FP(26); CASE_FP(27);
	CASE_FP(28); CASE_FP(29); CASE_FP(30); CASE_FP(31);
#undef CASE_FP
	}
}
#endif

static void apply_tracker_overrides(u32 id, struct pt_regs *regs)
{
	struct mydriver_hwbp_override ovs[MYDRIVER_MAX_HWBP_OVERRIDES];
	u32 count = 0;
	u32 i;

	if (!regs)
		return;

	for (i = 0; i < MAX_HWBP_TRACKERS; i++) {
		if (g_trackers[i].in_use && g_trackers[i].id == id) {
			count = g_trackers[i].override_count;
			if (count > MYDRIVER_MAX_HWBP_OVERRIDES)
				count = MYDRIVER_MAX_HWBP_OVERRIDES;
			if (count)
				memcpy(ovs, g_trackers[i].overrides,
				       count * sizeof(ovs[0]));
			break;
		}
	}

	for (i = 0; i < count; i++) {
		if (ovs[i].type == MYDRIVER_OV_GP && ovs[i].reg < 31) {
#ifdef CONFIG_ARM64
			regs->regs[ovs[i].reg] = ovs[i].val;
#endif
		} else if (ovs[i].type == MYDRIVER_OV_PC) {
#ifdef CONFIG_ARM64
			regs->pc = ovs[i].val;
#endif
		} else if (ovs[i].type == MYDRIVER_OV_FP_D ||
			   ovs[i].type == MYDRIVER_OV_FPSR ||
			   ovs[i].type == MYDRIVER_OV_FP_S) {
#ifdef CONFIG_ARM64
			apply_fp_override(ovs[i].type, ovs[i].reg, ovs[i].val);
#endif
		}
	}
}

static void hwbp_overflow_cb(struct perf_event *bp,
			     struct perf_sample_data *data,
			     struct pt_regs *regs)
{
	unsigned long flags;
	struct mydriver_hwbp_event ev;
	u32 next_head;
	u32 id;

	(void)data;
	id = (u32)(unsigned long)bp->overflow_handler_context;
	memset(&ev, 0, sizeof(ev));
	ev.tracker_id = id;
	ev.pid = current->tgid;
	ev.tid = current->pid;
	ev.addr = bp->attr.bp_addr;
	ev.pc = regs ? instruction_pointer(regs) : 0;
	ev.timestamp_ns = ktime_get_mono_fast_ns();

	spin_lock_irqsave(&g_ring_lock, flags);
	apply_tracker_overrides(id, regs);
	next_head = (g_ring_head + 1) % HWBP_RING_CAP;
	if (next_head == g_ring_tail)
		g_ring_tail = (g_ring_tail + 1) % HWBP_RING_CAP;
	g_ring[g_ring_head] = ev;
	g_ring_head = next_head;
	spin_unlock_irqrestore(&g_ring_lock, flags);
}
#endif

int mydriver_hwbp_init(void)
{
#ifdef CONFIG_HAVE_HW_BREAKPOINT
	read_arm64_debug_caps(&g_brps, &g_wrps);
	g_hwbp_ready = (g_brps > 0 || g_wrps > 0) ? 1 : 0;
	return g_hwbp_ready ? 0 : -ENODEV;
#else
	g_brps = 0;
	g_wrps = 0;
	g_hwbp_ready = 0;
	return -ENOSYS;
#endif
}

void mydriver_hwbp_exit(void)
{
	mydriver_hwbp_clear_all();
	g_hwbp_ready = 0;
}

void mydriver_hwbp_get_caps(u32 *brps, u32 *wrps, u32 *active, int *ready)
{
	u32 count = 0;
	u32 i;

	mutex_lock(&g_hwbp_lock);
	for (i = 0; i < MAX_HWBP_TRACKERS; i++) {
		if (g_trackers[i].in_use)
			count++;
	}
	mutex_unlock(&g_hwbp_lock);

	*brps = g_brps;
	*wrps = g_wrps;
	*active = count;
	*ready = g_hwbp_ready;
}

static int hwbp_install_common(pid_t pid_val, pid_t tid_val, u64 addr,
			       u32 bp_type, u32 bp_len,
			       u32 override_count,
			       const struct mydriver_hwbp_override *overrides,
			       u32 *out_id)
{
#ifndef CONFIG_HAVE_HW_BREAKPOINT
	(void)pid_val;
	(void)tid_val;
	(void)addr;
	(void)bp_type;
	(void)bp_len;
	(void)override_count;
	(void)overrides;
	(void)out_id;
	return -ENOSYS;
#else
	struct perf_event_attr attr;
	struct perf_event *bp;
	struct pid *pid;
	struct task_struct *task;
	pid_t target_tid;
	unsigned long flags;
	int slot = -1;
	u32 id;
	u32 i;

	if (!g_hwbp_ready)
		return -ENODEV;
	if (pid_val <= 0 || !addr)
		return -EINVAL;
	if (bp_len != 1 && bp_len != 2 && bp_len != 4 && bp_len != 8)
		return -EINVAL;
	if (override_count > MYDRIVER_MAX_HWBP_OVERRIDES)
		return -EINVAL;

	memset(&attr, 0, sizeof(attr));
	hw_breakpoint_init(&attr);
	attr.bp_addr = addr;
	attr.bp_len = bp_len;
	if (bp_type == MYDRIVER_BP_EXEC)
		attr.bp_type = HW_BREAKPOINT_X;
	else if (bp_type == MYDRIVER_BP_WRITE)
		attr.bp_type = HW_BREAKPOINT_W;
	else if (bp_type == MYDRIVER_BP_RW)
		attr.bp_type = HW_BREAKPOINT_RW;
	else
		return -EINVAL;

	target_tid = tid_val > 0 ? tid_val : pid_val;
	pid = find_get_pid(target_tid);
	if (!pid)
		return -ESRCH;
	task = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!task)
		return -ESRCH;

	mutex_lock(&g_hwbp_lock);
	for (i = 0; i < MAX_HWBP_TRACKERS; i++) {
		if (!g_trackers[i].in_use) {
			slot = (int)i;
			break;
		}
	}
	if (slot < 0) {
		mutex_unlock(&g_hwbp_lock);
		put_task_struct(task);
		return -ENOSPC;
	}

	id = g_next_id++;
	if (!g_next_id)
		g_next_id = 1;

	spin_lock_irqsave(&g_ring_lock, flags);
	g_trackers[slot].in_use = true;
	g_trackers[slot].id = id;
	g_trackers[slot].pid = pid_val;
	g_trackers[slot].tid = target_tid;
	g_trackers[slot].addr = addr;
	g_trackers[slot].override_count = override_count;
	if (override_count && overrides)
		memcpy(g_trackers[slot].overrides, overrides,
		       override_count * sizeof(overrides[0]));
	else
		memset(g_trackers[slot].overrides, 0,
		       sizeof(g_trackers[slot].overrides));
	spin_unlock_irqrestore(&g_ring_lock, flags);

	bp = perf_event_create_kernel_counter(&attr, -1, task,
						 hwbp_overflow_cb,
						 (void *)(unsigned long)id);
	put_task_struct(task);

	if (IS_ERR(bp)) {
		spin_lock_irqsave(&g_ring_lock, flags);
		memset(&g_trackers[slot], 0, sizeof(g_trackers[slot]));
		spin_unlock_irqrestore(&g_ring_lock, flags);
		mutex_unlock(&g_hwbp_lock);
		return (int)PTR_ERR(bp);
	}

	g_trackers[slot].bp = bp;
	*out_id = id;

	mutex_unlock(&g_hwbp_lock);
	return 0;
#endif
}

int mydriver_hwbp_install(struct mydriver_hwbp_install_req *req)
{
	return hwbp_install_common(req->pid, req->tid, req->addr,
				   req->bp_type, req->bp_len, 0, NULL,
				   &req->tracker_id);
}

int mydriver_hwbp_install_ex(struct mydriver_hwbp_install_ex_req *req)
{
	return hwbp_install_common(req->pid, req->tid, req->addr,
				   req->bp_type, req->bp_len,
				   req->override_count, req->overrides,
				   &req->tracker_id);
}

int mydriver_hwbp_set_overrides(const struct mydriver_hwbp_overrides_req *req)
{
	unsigned long flags;
	u32 i;
	int ret = -ENOENT;

	if (req->override_count > MYDRIVER_MAX_HWBP_OVERRIDES)
		return -EINVAL;

	mutex_lock(&g_hwbp_lock);
	spin_lock_irqsave(&g_ring_lock, flags);
	for (i = 0; i < MAX_HWBP_TRACKERS; i++) {
		if (g_trackers[i].in_use && g_trackers[i].id == req->tracker_id) {
			g_trackers[i].override_count = req->override_count;
			if (req->override_count)
				memcpy(g_trackers[i].overrides, req->overrides,
				       req->override_count * sizeof(req->overrides[0]));
			ret = 0;
			break;
		}
	}
	spin_unlock_irqrestore(&g_ring_lock, flags);
	mutex_unlock(&g_hwbp_lock);
	return ret;
}

int mydriver_hwbp_remove(u32 tracker_id)
{
#ifndef CONFIG_HAVE_HW_BREAKPOINT
	(void)tracker_id;
	return -ENOSYS;
#else
	struct perf_event *bp = NULL;
	u32 i;

	mutex_lock(&g_hwbp_lock);
	for (i = 0; i < MAX_HWBP_TRACKERS; i++) {
		if (g_trackers[i].in_use && g_trackers[i].id == tracker_id) {
			bp = g_trackers[i].bp;
			memset(&g_trackers[i], 0, sizeof(g_trackers[i]));
			break;
		}
	}
	mutex_unlock(&g_hwbp_lock);

	if (!bp)
		return -ENOENT;
	perf_event_release_kernel(bp);
	return 0;
#endif
}

void mydriver_hwbp_clear_all(void)
{
#ifdef CONFIG_HAVE_HW_BREAKPOINT
	struct perf_event *to_free[MAX_HWBP_TRACKERS];
	u32 count = 0;
	u32 i;

	mutex_lock(&g_hwbp_lock);
	for (i = 0; i < MAX_HWBP_TRACKERS; i++) {
		if (g_trackers[i].in_use && g_trackers[i].bp) {
			to_free[count++] = g_trackers[i].bp;
			memset(&g_trackers[i], 0, sizeof(g_trackers[i]));
		}
	}
	mutex_unlock(&g_hwbp_lock);

	for (i = 0; i < count; i++)
		perf_event_release_kernel(to_free[i]);
#endif
}

int mydriver_hwbp_poll(struct mydriver_hwbp_poll_req *req)
{
	struct mydriver_hwbp_event *tmp;
	unsigned long flags;
	u32 cap;
	u32 count = 0;

	if (req->max_events == 0 || req->max_events > MYDRIVER_MAX_HWBP_EVENTS)
		return -EINVAL;
	if (!req->events_ptr)
		return -EINVAL;

	cap = req->max_events;
	tmp = kmalloc_array(cap, sizeof(*tmp), GFP_KERNEL);
	if (!tmp)
		return -ENOMEM;

	spin_lock_irqsave(&g_ring_lock, flags);
	while (count < cap && g_ring_tail != g_ring_head) {
		tmp[count++] = g_ring[g_ring_tail];
		g_ring_tail = (g_ring_tail + 1) % HWBP_RING_CAP;
	}
	spin_unlock_irqrestore(&g_ring_lock, flags);

	req->out_count = count;
	if (count > 0 && copy_to_user((void __user *)(unsigned long)req->events_ptr,
				      tmp, (size_t)count * sizeof(*tmp))) {
		kfree(tmp);
		return -EFAULT;
	}

	kfree(tmp);
	return 0;
}
