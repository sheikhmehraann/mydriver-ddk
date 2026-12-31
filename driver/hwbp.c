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
static void hwbp_overflow_cb(struct perf_event *bp,
			     struct perf_sample_data *data,
			     struct pt_regs *regs)
{
	unsigned long flags;
	struct mydriver_hwbp_event ev;
	u32 next_head;

	(void)data;
	memset(&ev, 0, sizeof(ev));
	ev.tracker_id = (u32)(unsigned long)bp->overflow_handler_context;
	ev.pid = current->tgid;
	ev.tid = current->pid;
	ev.addr = bp->attr.bp_addr;
	ev.pc = regs ? instruction_pointer(regs) : 0;
	ev.timestamp_ns = ktime_get_mono_fast_ns();

	spin_lock_irqsave(&g_ring_lock, flags);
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

int mydriver_hwbp_install(struct mydriver_hwbp_install_req *req)
{
#ifndef CONFIG_HAVE_HW_BREAKPOINT
	(void)req;
	return -ENOSYS;
#else
	struct perf_event_attr attr;
	struct perf_event *bp;
	struct pid *pid;
	struct task_struct *task;
	pid_t target_tid;
	int slot = -1;
	u32 id;
	u32 i;

	if (!g_hwbp_ready)
		return -ENODEV;
	if (req->pid <= 0 || !req->addr)
		return -EINVAL;
	if (req->bp_len != 1 && req->bp_len != 2 && req->bp_len != 4 && req->bp_len != 8)
		return -EINVAL;

	memset(&attr, 0, sizeof(attr));
	hw_breakpoint_init(&attr);
	attr.bp_addr = req->addr;
	attr.bp_len = req->bp_len;
	if (req->bp_type == MYDRIVER_BP_EXEC)
		attr.bp_type = HW_BREAKPOINT_X;
	else if (req->bp_type == MYDRIVER_BP_WRITE)
		attr.bp_type = HW_BREAKPOINT_W;
	else if (req->bp_type == MYDRIVER_BP_RW)
		attr.bp_type = HW_BREAKPOINT_RW;
	else
		return -EINVAL;

	target_tid = req->tid > 0 ? req->tid : req->pid;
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

	bp = perf_event_create_kernel_counter(&attr, -1, task,
						 hwbp_overflow_cb,
						 (void *)(unsigned long)id);
	put_task_struct(task);

	if (IS_ERR(bp)) {
		mutex_unlock(&g_hwbp_lock);
		return (int)PTR_ERR(bp);
	}

	g_trackers[slot].in_use = true;
	g_trackers[slot].id = id;
	g_trackers[slot].pid = req->pid;
	g_trackers[slot].tid = target_tid;
	g_trackers[slot].addr = req->addr;
	g_trackers[slot].bp = bp;
	req->tracker_id = id;

	mutex_unlock(&g_hwbp_lock);
	return 0;
#endif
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
