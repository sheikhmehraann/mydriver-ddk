#ifndef MYDRIVER_INTERNAL_H
#define MYDRIVER_INTERNAL_H

#include <linux/atomic.h>
#include <linux/fs.h>
#include "mydriver_ioctl.h"

struct mydriver_state {
	atomic_t enabled;
	atomic_t active_requests;
};

extern struct mydriver_state g_driver_state;

long mydriver_unlocked_ioctl(struct file *file, unsigned int cmd, unsigned long arg);

int mydriver_rw_single(struct mydriver_rw_req *req);
int mydriver_rw_batch(struct mydriver_batch_req *req);
int mydriver_v2p_batch(struct mydriver_v2p_req *req);
int mydriver_read_chain(struct mydriver_chain_req *req);
int mydriver_enum_regions(struct mydriver_enum_regions_req *req);
int mydriver_scan(struct mydriver_scan_req *req);
int mydriver_scan_refine(struct mydriver_refine_req *req);

int mydriver_hwbp_init(void);
void mydriver_hwbp_exit(void);
void mydriver_hwbp_get_caps(u32 *brps, u32 *wrps, u32 *active, int *ready);
int mydriver_hwbp_install(struct mydriver_hwbp_install_req *req);
int mydriver_hwbp_install_ex(struct mydriver_hwbp_install_ex_req *req);
int mydriver_hwbp_set_overrides(const struct mydriver_hwbp_overrides_req *req);
int mydriver_hwbp_remove(u32 tracker_id);
void mydriver_hwbp_clear_all(void);
int mydriver_hwbp_poll(struct mydriver_hwbp_poll_req *req);

#endif
