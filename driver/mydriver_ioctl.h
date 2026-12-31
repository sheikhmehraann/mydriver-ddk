#ifndef MYDRIVER_IOCTL_H
#define MYDRIVER_IOCTL_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

#define MYDRIVER_DEVICE_NAME "mydriver"
#define MYDRIVER_DEVICE_PATH "/dev/mydriver"
#define MYDRIVER_MAGIC       0x464F52474558ULL
#define MYDRIVER_VER_MAJOR   1
#define MYDRIVER_VER_MINOR   0
#define MYDRIVER_VER_PATCH   3

#define MYDRIVER_MAX_SINGLE_SIZE   (64ULL * 1024 * 1024)
#define MYDRIVER_MAX_BATCH_COUNT   4096U
#define MYDRIVER_MAX_BATCH_BYTES   (128ULL * 1024 * 1024)
#define MYDRIVER_MAX_V2P_COUNT     4096U
#define MYDRIVER_MAX_CHAIN_COUNT   1024U
#define MYDRIVER_MAX_CHAIN_OFFSETS 4096U
#define MYDRIVER_MAX_CHAIN_BYTES   (4ULL * 1024 * 1024)
#define MYDRIVER_MAX_REGION_COUNT  4096U
#define MYDRIVER_MAX_SCAN_PATTERN  256U
#define MYDRIVER_MAX_SCAN_RESULTS  16384U
#define MYDRIVER_MAX_HWBP_EVENTS   128U

#define MYDRIVER_IOC_MAGIC 'F'

#define MYDRIVER_FLAG_ENABLED      (1U << 0)
#define MYDRIVER_FLAG_HWBP_READY   (1U << 1)

struct mydriver_info {
	uint64_t magic;
	uint32_t version_major;
	uint32_t version_minor;
	uint32_t version_patch;
	uint32_t flags;
	uint32_t kernel_version;
	uint32_t page_size;
	uint32_t hwbp_brps;
	uint32_t hwbp_wrps;
	uint32_t active_hwbp;
	uint32_t active_requests;
};

struct mydriver_rw_req {
	int32_t pid;
	uint32_t write;
	uint64_t addr;
	uint64_t size;
	uint64_t buf_ptr;
};

struct mydriver_batch_entry {
	uint64_t addr;
	uint64_t size;
	uint64_t buf_ptr;
	int32_t status;
	uint32_t reserved;
};

struct mydriver_batch_req {
	int32_t pid;
	uint32_t write;
	uint32_t count;
	uint32_t completed;
	uint64_t entries_ptr;
};

struct mydriver_v2p_entry {
	uint64_t va;
	uint64_t pa;
	uint64_t flags;
};

struct mydriver_v2p_req {
	int32_t pid;
	uint32_t count;
	uint64_t entries_ptr;
};

struct mydriver_chain_desc {
	uint64_t base_addr;
	uint32_t offset_index;
	uint32_t offset_count;
	uint32_t read_size;
	uint32_t ptr_size;
	uint64_t out_offset;
	int32_t status;
	uint32_t reserved;
};

struct mydriver_chain_req {
	int32_t pid;
	uint32_t chain_count;
	uint32_t offset_count;
	uint32_t reserved;
	uint64_t chains_ptr;
	uint64_t offsets_ptr;
	uint64_t data_ptr;
	uint64_t data_size;
};

#define MYDRIVER_REGION_FILTER_ALL  0U
#define MYDRIVER_REGION_FILTER_READ 1U
#define MYDRIVER_REGION_FILTER_EXEC 2U
#define MYDRIVER_REGION_FILTER_RW   3U

#define MYDRIVER_PROT_READ  (1ULL << 0)
#define MYDRIVER_PROT_WRITE (1ULL << 1)
#define MYDRIVER_PROT_EXEC  (1ULL << 2)

struct mydriver_region_entry {
	uint64_t start;
	uint64_t end;
	uint64_t flags;
};

struct mydriver_enum_regions_req {
	int32_t pid;
	uint32_t filter;
	uint64_t start_va;
	uint64_t end_va;
	uint32_t max_entries;
	uint32_t out_count;
	uint64_t entries_ptr;
};

struct mydriver_scan_req {
	int32_t pid;
	uint32_t pattern_len;
	uint64_t start_va;
	uint64_t end_va;
	uint64_t pattern_ptr;
	uint64_t mask_ptr;
	uint32_t max_results;
	uint32_t out_count;
	uint64_t results_ptr;
};

struct mydriver_refine_req {
	int32_t pid;
	uint32_t pattern_len;
	uint32_t in_count;
	uint32_t out_count;
	uint64_t pattern_ptr;
	uint64_t mask_ptr;
	uint64_t in_addrs_ptr;
	uint64_t out_addrs_ptr;
};

#define MYDRIVER_BP_EXEC  4U
#define MYDRIVER_BP_WRITE 2U
#define MYDRIVER_BP_RW    3U

#define MYDRIVER_MAX_HWBP_OVERRIDES 10U

#define MYDRIVER_OV_NONE   0U
#define MYDRIVER_OV_GP     1U
#define MYDRIVER_OV_FP_D   2U
#define MYDRIVER_OV_FPSR   3U
#define MYDRIVER_OV_PC     4U
#define MYDRIVER_OV_FP_S   5U

struct mydriver_hwbp_override {
	uint32_t type;
	uint32_t reg;
	uint64_t val;
};

struct mydriver_hwbp_install_req {
	int32_t pid;
	int32_t tid;
	uint64_t addr;
	uint32_t bp_type;
	uint32_t bp_len;
	uint32_t tracker_id;
	uint32_t reserved;
};

struct mydriver_hwbp_install_ex_req {
	int32_t pid;
	int32_t tid;
	uint64_t addr;
	uint32_t bp_type;
	uint32_t bp_len;
	uint32_t flags;
	uint32_t override_count;
	uint32_t tracker_id;
	uint32_t reserved;
	struct mydriver_hwbp_override overrides[MYDRIVER_MAX_HWBP_OVERRIDES];
};

struct mydriver_hwbp_overrides_req {
	uint32_t tracker_id;
	uint32_t override_count;
	struct mydriver_hwbp_override overrides[MYDRIVER_MAX_HWBP_OVERRIDES];
};

struct mydriver_hwbp_event {
	uint32_t tracker_id;
	int32_t pid;
	int32_t tid;
	uint32_t reserved;
	uint64_t addr;
	uint64_t pc;
	uint64_t timestamp_ns;
};

struct mydriver_hwbp_poll_req {
	uint32_t max_events;
	uint32_t out_count;
	uint64_t events_ptr;
};

#define MYDRIVER_IOCTL_GET_INFO            _IOR(MYDRIVER_IOC_MAGIC, 0x01, struct mydriver_info)
#define MYDRIVER_IOCTL_SET_ENABLED         _IOW(MYDRIVER_IOC_MAGIC, 0x02, uint32_t)
#define MYDRIVER_IOCTL_RW_SINGLE           _IOWR(MYDRIVER_IOC_MAGIC, 0x03, struct mydriver_rw_req)
#define MYDRIVER_IOCTL_RW_BATCH            _IOWR(MYDRIVER_IOC_MAGIC, 0x04, struct mydriver_batch_req)
#define MYDRIVER_IOCTL_V2P_BATCH           _IOWR(MYDRIVER_IOC_MAGIC, 0x05, struct mydriver_v2p_req)
#define MYDRIVER_IOCTL_READ_CHAIN          _IOWR(MYDRIVER_IOC_MAGIC, 0x06, struct mydriver_chain_req)
#define MYDRIVER_IOCTL_ENUM_REGIONS        _IOWR(MYDRIVER_IOC_MAGIC, 0x07, struct mydriver_enum_regions_req)
#define MYDRIVER_IOCTL_SCAN                _IOWR(MYDRIVER_IOC_MAGIC, 0x08, struct mydriver_scan_req)
#define MYDRIVER_IOCTL_SCAN_REFINE         _IOWR(MYDRIVER_IOC_MAGIC, 0x09, struct mydriver_refine_req)
#define MYDRIVER_IOCTL_HWBP_INSTALL        _IOWR(MYDRIVER_IOC_MAGIC, 0x0A, struct mydriver_hwbp_install_req)
#define MYDRIVER_IOCTL_HWBP_REMOVE         _IOW(MYDRIVER_IOC_MAGIC, 0x0B, uint32_t)
#define MYDRIVER_IOCTL_HWBP_CLEAR          _IO(MYDRIVER_IOC_MAGIC, 0x0C)
#define MYDRIVER_IOCTL_HWBP_POLL           _IOWR(MYDRIVER_IOC_MAGIC, 0x0D, struct mydriver_hwbp_poll_req)
#define MYDRIVER_IOCTL_HWBP_INSTALL_EX     _IOWR(MYDRIVER_IOC_MAGIC, 0x0E, struct mydriver_hwbp_install_ex_req)
#define MYDRIVER_IOCTL_HWBP_SET_OVERRIDES  _IOW(MYDRIVER_IOC_MAGIC, 0x0F, struct mydriver_hwbp_overrides_req)

#endif
