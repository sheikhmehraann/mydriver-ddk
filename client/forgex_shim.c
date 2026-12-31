#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "../include/mydriver_ioctl.h"

#ifndef __NR_getresuid
#define __NR_getresuid 148
#endif

#define FORGEX_CMD_BASE       0x464F52474558ULL
#define FORGEX_CMD_PROBE      0x464F52474558ULL
#define FORGEX_CMD_RW_SINGLE  0x464F52474559ULL
#define FORGEX_CMD_HWBP_CAPS  0x464F52474562ULL
#define FORGEX_CMD_HWBP_INST  0x464F52474563ULL
#define FORGEX_CMD_HWBP_REM   0x464F52474564ULL
#define FORGEX_CMD_HWBP_CLR   0x464F52474565ULL
#define FORGEX_CMD_HWBP_POLL  0x464F52474567ULL
#define FORGEX_CMD_HWBP_CTL   0x464F52474569ULL

#define MAX_SHIM_TRACKERS 32

struct shim_tracker {
	int used;
	int32_t pid;
	uint64_t addr;
	uint32_t bp_type;
	uint32_t tracker_id;
	uint32_t override_count;
	struct mydriver_hwbp_override overrides[MYDRIVER_MAX_HWBP_OVERRIDES];
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_fd = -1;
static struct shim_tracker g_trackers[MAX_SHIM_TRACKERS];

__attribute__((constructor)) static void forgex_shim_init(void)
{
	unsetenv("LD_PRELOAD");
}

static inline long raw_syscall6(long n, long a1, long a2, long a3,
				long a4, long a5, long a6)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a1;
	register long x1 __asm__("x1") = a2;
	register long x2 __asm__("x2") = a3;
	register long x3 __asm__("x3") = a4;
	register long x4 __asm__("x4") = a5;
	register long x5 __asm__("x5") = a6;

	__asm__ volatile("svc #0"
			 : "+r"(x0)
			 : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
			 : "memory", "cc");
	if (x0 < 0 && x0 >= -4095) {
		errno = (int)(-x0);
		return -1;
	}
	return x0;
}

static int ensure_driver(void)
{
	uint32_t en = 1;

	if (g_fd >= 0)
		return g_fd;
	g_fd = open(MYDRIVER_DEVICE_PATH, O_RDWR);
	if (g_fd < 0)
		return -1;
	(void)ioctl(g_fd, MYDRIVER_IOCTL_SET_ENABLED, &en);
	return g_fd;
}

static int fail_errno(int err)
{
	errno = err;
	return -1;
}

static long handle_probe(void *arg2, size_t arg3)
{
	struct mydriver_info info;
	uint8_t *out;
	uint32_t val32;
	uint16_t val16;
	int fd;

	fd = ensure_driver();
	if (fd < 0)
		return -1;
	if (ioctl(fd, MYDRIVER_IOCTL_GET_INFO, &info) < 0)
		return -1;

	if (!arg2 && arg3 == 0)
		return (long)MYDRIVER_MAGIC;

	if (!arg2 || arg3 < 0x50)
		return fail_errno(EINVAL);

	out = (uint8_t *)arg2;
	memset(out, 0, 0x50);
	memcpy(out + 0x00, &info.magic, 8);
	val32 = 0x50;
	memcpy(out + 0x08, &val32, 4);
	val16 = 3;
	memcpy(out + 0x0c, &val16, 2);
	val16 = 1;
	memcpy(out + 0x0e, &val16, 2);
	val32 = 1;
	memcpy(out + 0x10, &val32, 4);
	val16 = 3;
	memcpy(out + 0x14, &val16, 2);
	out[0x16] = 0;
	out[0x17] = 1;
	memcpy(out + 0x18, &info.kernel_version, 4);
	memcpy(out + 0x1c, &info.page_size, 4);
	out[0x24] = (info.flags & MYDRIVER_FLAG_HWBP_READY) ? 1 : 0;
	out[0x25] = 1;
	out[0x26] = 1;
	out[0x27] = 1;
	return (long)MYDRIVER_MAGIC;
}

static long handle_rw_single(void *arg2, size_t arg3)
{
	struct mydriver_rw_req req;
	uint8_t *buf = (uint8_t *)arg2;
	int32_t pid;
	uint64_t addr, size;
	int fd;

	if (!buf || arg3 < 0x18)
		return fail_errno(EINVAL);

	memcpy(&pid, buf + 0x00, 4);
	memcpy(&addr, buf + 0x08, 8);
	memcpy(&size, buf + 0x10, 8);
	if (size == 0 || arg3 != 0x18 + size)
		return fail_errno(EINVAL);

	fd = ensure_driver();
	if (fd < 0)
		return -1;

	req.pid = pid;
	req.write = 0;
	req.addr = addr;
	req.size = size;
	req.buf_ptr = (uint64_t)(uintptr_t)(buf + 0x18);
	return ioctl(fd, MYDRIVER_IOCTL_RW_SINGLE, &req);
}

static long handle_hwbp_caps(void *arg2, size_t arg3)
{
	struct mydriver_info info;
	uint32_t caps[8];
	int fd;

	if (!arg2 || arg3 < 0x20)
		return fail_errno(EINVAL);

	fd = ensure_driver();
	if (fd < 0)
		return -1;
	if (ioctl(fd, MYDRIVER_IOCTL_GET_INFO, &info) < 0)
		return -1;

	caps[0] = info.hwbp_brps;
	caps[1] = info.hwbp_wrps;
	caps[2] = (info.flags & MYDRIVER_FLAG_HWBP_READY) ? 1U : 0U;
	caps[3] = MYDRIVER_MAX_HWBP_OVERRIDES;
	caps[4] = 0x320U;
	caps[5] = 0xc0U;
	caps[6] = (2U << 24) | 0x27U;
	caps[7] = (info.flags & MYDRIVER_FLAG_HWBP_READY) ? 1U : 0U;
	memcpy(arg2, caps, sizeof(caps));
	return 0;
}

static long handle_hwbp_install(void *arg2, size_t arg3)
{
	struct mydriver_hwbp_install_ex_req req;
	const uint8_t *in = (const uint8_t *)arg2;
	int fd;
	int slot = -1;

	if (!in || arg3 < 0xc0)
		return fail_errno(EINVAL);

	fd = ensure_driver();
	if (fd < 0)
		return -1;

	memset(&req, 0, sizeof(req));
	memcpy(&req.pid, in + 0x00, 4);
	memcpy(&req.bp_len, in + 0x04, 4);
	memcpy(&req.bp_type, in + 0x08, 4);
	memcpy(&req.override_count, in + 0x0c, 4);
	memcpy(&req.addr, in + 0x10, 8);
	memcpy(&req.flags, in + 0x18, 4);
	req.tid = req.pid;
	if (req.override_count > MYDRIVER_MAX_HWBP_OVERRIDES)
		return fail_errno(EINVAL);
	if (req.override_count)
		memcpy(req.overrides, in + 0x20,
		       req.override_count * sizeof(req.overrides[0]));

	for (int i = 0; i < MAX_SHIM_TRACKERS; i++) {
		if (!g_trackers[i].used) {
			slot = i;
			break;
		}
	}
	if (slot < 0)
		return fail_errno(ENOSPC);

	if (ioctl(fd, MYDRIVER_IOCTL_HWBP_INSTALL_EX, &req) < 0)
		return -1;

	g_trackers[slot].used = 1;
	g_trackers[slot].pid = req.pid;
	g_trackers[slot].addr = req.addr;
	g_trackers[slot].bp_type = req.bp_type;
	g_trackers[slot].tracker_id = req.tracker_id;
	g_trackers[slot].override_count = req.override_count;
	if (req.override_count)
		memcpy(g_trackers[slot].overrides, req.overrides,
		       req.override_count * sizeof(req.overrides[0]));
	return 0;
}

static long handle_hwbp_remove(void *arg2, size_t arg3)
{
	const uint8_t *in = (const uint8_t *)arg2;
	int32_t pid;
	uint32_t bp_type;
	uint64_t addr;
	int fd;

	if (!in || arg3 < 0x18)
		return fail_errno(EINVAL);

	fd = ensure_driver();
	if (fd < 0)
		return -1;

	memcpy(&pid, in + 0x00, 4);
	memcpy(&bp_type, in + 0x08, 4);
	memcpy(&addr, in + 0x10, 8);

	for (int i = 0; i < MAX_SHIM_TRACKERS; i++) {
		if (g_trackers[i].used && g_trackers[i].pid == pid &&
		    g_trackers[i].addr == addr &&
		    (bp_type == 0 || g_trackers[i].bp_type == bp_type)) {
			uint32_t id = g_trackers[i].tracker_id;
			int rc = ioctl(fd, MYDRIVER_IOCTL_HWBP_REMOVE, &id);
			if (rc == 0)
				g_trackers[i].used = 0;
			return rc;
		}
	}
	return fail_errno(ENOENT);
}

static long handle_hwbp_clear(void *arg2, size_t arg3)
{
	const uint8_t *in = (const uint8_t *)arg2;
	int32_t pid = 0;
	uint64_t addr = 0;
	int fd;

	if (!in || arg3 < 0x10)
		return fail_errno(EINVAL);

	fd = ensure_driver();
	if (fd < 0)
		return -1;

	memcpy(&pid, in + 0x00, 4);
	memcpy(&addr, in + 0x08, 8);

	if (addr == 0) {
		int rc = ioctl(fd, MYDRIVER_IOCTL_HWBP_CLEAR);
		if (rc == 0)
			memset(g_trackers, 0, sizeof(g_trackers));
		return rc;
	}

	for (int i = 0; i < MAX_SHIM_TRACKERS; i++) {
		if (g_trackers[i].used && g_trackers[i].pid == pid &&
		    g_trackers[i].addr == addr) {
			uint32_t id = g_trackers[i].tracker_id;
			(void)ioctl(fd, MYDRIVER_IOCTL_HWBP_REMOVE, &id);
			g_trackers[i].used = 0;
		}
	}
	return 0;
}

static long handle_hwbp_poll(void *arg2, size_t arg3)
{
	uint8_t *buf = (uint8_t *)arg2;
	struct mydriver_hwbp_poll_req req;
	struct mydriver_hwbp_event evs[32];
	uint32_t max_ev;
	uint32_t out_cnt = 0;
	int fd;

	if (!buf || arg3 < 0x18)
		return fail_errno(EINVAL);

	memcpy(&max_ev, buf + 0x04, 4);
	if (max_ev > 32)
		max_ev = 32;
	if (arg3 < 0x18 + (size_t)max_ev * 0x320)
		max_ev = (uint32_t)((arg3 - 0x18) / 0x320);

	if (max_ev == 0) {
		memcpy(buf + 0x10, &out_cnt, 4);
		return 0;
	}

	fd = ensure_driver();
	if (fd < 0)
		return -1;

	memset(&req, 0, sizeof(req));
	req.max_events = max_ev;
	req.events_ptr = (uint64_t)(uintptr_t)evs;
	if (ioctl(fd, MYDRIVER_IOCTL_HWBP_POLL, &req) < 0)
		return -1;

	out_cnt = req.out_count;
	memcpy(buf + 0x10, &out_cnt, 4);
	for (uint32_t i = 0; i < out_cnt; i++) {
		uint8_t *dst = buf + 0x18 + (size_t)i * 0x320;
		memset(dst, 0, 0x320);
		memcpy(dst + 0x00, &evs[i].pid, 4);
		memcpy(dst + 0x04, &evs[i].tid, 4);
		memcpy(dst + 0x08, &evs[i].addr, 8);
		memcpy(dst + 0x10, &evs[i].pc, 8);
		memcpy(dst + 0x318, &evs[i].timestamp_ns, 8);
	}
	return 0;
}

static long handle_hwbp_ctl(void *arg2, size_t arg3)
{
	const uint8_t *in = (const uint8_t *)arg2;
	struct mydriver_hwbp_overrides_req req;
	int32_t pid;
	uint32_t ov_type, reg;
	uint64_t addr, val;
	int fd;

	if (!in || arg3 < 0x20)
		return fail_errno(EINVAL);

	memcpy(&pid, in + 0x00, 4);
	memcpy(&ov_type, in + 0x04, 4);
	memcpy(&addr, in + 0x08, 8);
	memcpy(&reg, in + 0x10, 4);
	memcpy(&val, in + 0x18, 8);
	addr &= 0x00ffffffffffffffULL;

	if (pid <= 0 || ov_type > 6 || reg > 0x20)
		return fail_errno(EINVAL);

	fd = ensure_driver();
	if (fd < 0)
		return -1;

	for (int i = 0; i < MAX_SHIM_TRACKERS; i++) {
		if (!g_trackers[i].used || g_trackers[i].pid != pid ||
		    (g_trackers[i].addr & 0x00ffffffffffffffULL) != addr)
			continue;

		uint32_t idx = g_trackers[i].override_count;
		uint32_t found = 0;

		for (uint32_t j = 0; j < idx; j++) {
			if (g_trackers[i].overrides[j].type == ov_type &&
			    g_trackers[i].overrides[j].reg == reg) {
				g_trackers[i].overrides[j].val = val;
				found = 1;
				break;
			}
		}
		if (!found) {
			if (idx >= MYDRIVER_MAX_HWBP_OVERRIDES)
				return fail_errno(ENOSPC);
			g_trackers[i].overrides[idx].type = ov_type;
			g_trackers[i].overrides[idx].reg = reg;
			g_trackers[i].overrides[idx].val = val;
			g_trackers[i].override_count = idx + 1;
		}

		memset(&req, 0, sizeof(req));
		req.tracker_id = g_trackers[i].tracker_id;
		req.override_count = g_trackers[i].override_count;
		memcpy(req.overrides, g_trackers[i].overrides,
		       req.override_count * sizeof(req.overrides[0]));
		return ioctl(fd, MYDRIVER_IOCTL_HWBP_SET_OVERRIDES, &req);
	}

	return fail_errno(ENOENT);
}

long syscall(long number, ...)
{
	va_list ap;
	long a1, a2, a3, a4, a5, a6;
	long ret;

	va_start(ap, number);
	a1 = va_arg(ap, long);
	a2 = va_arg(ap, long);
	a3 = va_arg(ap, long);
	a4 = va_arg(ap, long);
	a5 = va_arg(ap, long);
	a6 = va_arg(ap, long);
	va_end(ap);

	if (number == __NR_getresuid &&
	    (uint64_t)a1 >= FORGEX_CMD_BASE &&
	    (uint64_t)a1 <= FORGEX_CMD_BASE + 0x13ULL) {
		pthread_mutex_lock(&g_lock);
		switch ((uint64_t)a1) {
		case FORGEX_CMD_PROBE:
			ret = handle_probe((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_RW_SINGLE:
			ret = handle_rw_single((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_HWBP_CAPS:
			ret = handle_hwbp_caps((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_HWBP_INST:
			ret = handle_hwbp_install((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_HWBP_REM:
			ret = handle_hwbp_remove((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_HWBP_CLR:
			ret = handle_hwbp_clear((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_HWBP_POLL:
			ret = handle_hwbp_poll((void *)(uintptr_t)a2, (size_t)a3);
			break;
		case FORGEX_CMD_HWBP_CTL:
			ret = handle_hwbp_ctl((void *)(uintptr_t)a2, (size_t)a3);
			break;
		default:
			errno = ENOSYS;
			ret = -1;
			break;
		}
		pthread_mutex_unlock(&g_lock);
		return ret;
	}

	return raw_syscall6(number, a1, a2, a3, a4, a5, a6);
}
