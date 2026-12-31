#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "../include/mydriver_ioctl.h"

static void print_usage(const char *prog)
{
	fprintf(stderr,
		"Usage: %s <command> [args]\n"
		"Commands:\n"
		"  info\n"
		"  enable <0|1>\n"
		"  read <pid> <hex_addr> <size>\n"
		"  write <pid> <hex_addr> <hex_bytes>\n"
		"  v2p <pid> <hex_addr>\n"
		"  regions <pid> [filter:0-3]\n"
		"  hwbp-install <pid> <tid> <hex_addr> <type:2|3|4> <len:1|2|4|8>\n"
		"  hwbp-remove <id>\n"
		"  hwbp-clear\n"
		"  hwbp-poll\n",
		prog);
}

static int hex_to_bytes(const char *hex, uint8_t *out, size_t max_len)
{
	size_t len = strlen(hex);
	size_t i;

	if (len == 0 || (len % 2) != 0 || (len / 2) > max_len)
		return -1;
	for (i = 0; i < len / 2; i++) {
		unsigned int b = 0;
		if (sscanf(hex + i * 2, "%2x", &b) != 1)
			return -1;
		out[i] = (uint8_t)b;
	}
	return (int)(len / 2);
}

int main(int argc, char **argv)
{
	int fd;
	int rc = 0;

	if (argc < 2) {
		print_usage(argv[0]);
		return 1;
	}

	fd = open(MYDRIVER_DEVICE_PATH, O_RDWR);
	if (fd < 0) {
		perror("open " MYDRIVER_DEVICE_PATH);
		return 1;
	}

	if (strcmp(argv[1], "info") == 0) {
		struct mydriver_info info;

		memset(&info, 0, sizeof(info));
		if (ioctl(fd, MYDRIVER_IOCTL_GET_INFO, &info) < 0) {
			perror("MYDRIVER_IOCTL_GET_INFO");
			rc = 1;
		} else {
			printf("magic=0x%llx ver=%u.%u.%u flags=0x%x kver=0x%x page=%u brps=%u wrps=%u active_hwbp=%u active_req=%u\n",
			       (unsigned long long)info.magic,
			       info.version_major, info.version_minor, info.version_patch,
			       info.flags, info.kernel_version, info.page_size,
			       info.hwbp_brps, info.hwbp_wrps, info.active_hwbp,
			       info.active_requests);
		}
	} else if (strcmp(argv[1], "enable") == 0 && argc >= 3) {
		uint32_t val = (uint32_t)strtoul(argv[2], NULL, 0);

		if (ioctl(fd, MYDRIVER_IOCTL_SET_ENABLED, &val) < 0) {
			perror("MYDRIVER_IOCTL_SET_ENABLED");
			rc = 1;
		}
	} else if (strcmp(argv[1], "read") == 0 && argc >= 5) {
		struct mydriver_rw_req req;
		uint8_t *buf;
		uint64_t i;

		memset(&req, 0, sizeof(req));
		req.pid = (int32_t)strtol(argv[2], NULL, 10);
		req.addr = strtoull(argv[3], NULL, 16);
		req.size = strtoull(argv[4], NULL, 0);
		if (req.size == 0 || req.size > MYDRIVER_MAX_SINGLE_SIZE) {
			fprintf(stderr, "invalid size\n");
			close(fd);
			return 1;
		}
		buf = malloc((size_t)req.size);
		if (!buf) {
			close(fd);
			return 1;
		}
		req.buf_ptr = (uint64_t)(unsigned long)buf;
		if (ioctl(fd, MYDRIVER_IOCTL_RW_SINGLE, &req) < 0) {
			perror("MYDRIVER_IOCTL_RW_SINGLE");
			rc = 1;
		} else {
			for (i = 0; i < req.size; i++)
				printf("%02x", buf[i]);
			printf("\n");
		}
		free(buf);
	} else if (strcmp(argv[1], "write") == 0 && argc >= 5) {
		struct mydriver_rw_req req;
		uint8_t buf[4096];
		int n = hex_to_bytes(argv[4], buf, sizeof(buf));

		if (n <= 0) {
			fprintf(stderr, "invalid hex payload\n");
			close(fd);
			return 1;
		}
		memset(&req, 0, sizeof(req));
		req.pid = (int32_t)strtol(argv[2], NULL, 10);
		req.write = 1;
		req.addr = strtoull(argv[3], NULL, 16);
		req.size = (uint64_t)n;
		req.buf_ptr = (uint64_t)(unsigned long)buf;
		if (ioctl(fd, MYDRIVER_IOCTL_RW_SINGLE, &req) < 0) {
			perror("MYDRIVER_IOCTL_RW_SINGLE");
			rc = 1;
		}
	} else if (strcmp(argv[1], "v2p") == 0 && argc >= 4) {
		struct mydriver_v2p_entry entry;
		struct mydriver_v2p_req req;

		memset(&entry, 0, sizeof(entry));
		memset(&req, 0, sizeof(req));
		entry.va = strtoull(argv[3], NULL, 16);
		req.pid = (int32_t)strtol(argv[2], NULL, 10);
		req.count = 1;
		req.entries_ptr = (uint64_t)(unsigned long)&entry;
		if (ioctl(fd, MYDRIVER_IOCTL_V2P_BATCH, &req) < 0) {
			perror("MYDRIVER_IOCTL_V2P_BATCH");
			rc = 1;
		} else {
			printf("va=0x%llx pa=0x%llx valid=%llu\n",
			       (unsigned long long)entry.va,
			       (unsigned long long)entry.pa,
			       (unsigned long long)entry.flags);
		}
	} else if (strcmp(argv[1], "regions") == 0 && argc >= 3) {
		struct mydriver_region_entry *entries;
		struct mydriver_enum_regions_req req;
		uint32_t i;

		entries = calloc(256, sizeof(*entries));
		if (!entries) {
			close(fd);
			return 1;
		}
		memset(&req, 0, sizeof(req));
		req.pid = (int32_t)strtol(argv[2], NULL, 10);
		req.filter = argc >= 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : MYDRIVER_REGION_FILTER_ALL;
		req.max_entries = 256;
		req.entries_ptr = (uint64_t)(unsigned long)entries;
		if (ioctl(fd, MYDRIVER_IOCTL_ENUM_REGIONS, &req) < 0) {
			perror("MYDRIVER_IOCTL_ENUM_REGIONS");
			rc = 1;
		} else {
			for (i = 0; i < req.out_count; i++) {
				printf("0x%012llx-0x%012llx flags=0x%llx\n",
				       (unsigned long long)entries[i].start,
				       (unsigned long long)entries[i].end,
				       (unsigned long long)entries[i].flags);
			}
		}
		free(entries);
	} else if (strcmp(argv[1], "hwbp-install") == 0 && argc >= 7) {
		struct mydriver_hwbp_install_req req;

		memset(&req, 0, sizeof(req));
		req.pid = (int32_t)strtol(argv[2], NULL, 10);
		req.tid = (int32_t)strtol(argv[3], NULL, 10);
		req.addr = strtoull(argv[4], NULL, 16);
		req.bp_type = (uint32_t)strtoul(argv[5], NULL, 0);
		req.bp_len = (uint32_t)strtoul(argv[6], NULL, 0);
		if (ioctl(fd, MYDRIVER_IOCTL_HWBP_INSTALL, &req) < 0) {
			perror("MYDRIVER_IOCTL_HWBP_INSTALL");
			rc = 1;
		} else {
			printf("tracker_id=%u\n", req.tracker_id);
		}
	} else if (strcmp(argv[1], "hwbp-remove") == 0 && argc >= 3) {
		uint32_t id = (uint32_t)strtoul(argv[2], NULL, 0);

		if (ioctl(fd, MYDRIVER_IOCTL_HWBP_REMOVE, &id) < 0) {
			perror("MYDRIVER_IOCTL_HWBP_REMOVE");
			rc = 1;
		}
	} else if (strcmp(argv[1], "hwbp-clear") == 0) {
		if (ioctl(fd, MYDRIVER_IOCTL_HWBP_CLEAR) < 0) {
			perror("MYDRIVER_IOCTL_HWBP_CLEAR");
			rc = 1;
		}
	} else if (strcmp(argv[1], "hwbp-poll") == 0) {
		struct mydriver_hwbp_event events[32];
		struct mydriver_hwbp_poll_req req;
		uint32_t i;

		memset(&req, 0, sizeof(req));
		req.max_events = 32;
		req.events_ptr = (uint64_t)(unsigned long)events;
		if (ioctl(fd, MYDRIVER_IOCTL_HWBP_POLL, &req) < 0) {
			perror("MYDRIVER_IOCTL_HWBP_POLL");
			rc = 1;
		} else {
			for (i = 0; i < req.out_count; i++) {
				printf("id=%u pid=%d tid=%d addr=0x%llx pc=0x%llx ts=%llu\n",
				       events[i].tracker_id, events[i].pid, events[i].tid,
				       (unsigned long long)events[i].addr,
				       (unsigned long long)events[i].pc,
				       (unsigned long long)events[i].timestamp_ns);
			}
		}
	} else {
		print_usage(argv[0]);
		rc = 1;
	}

	close(fd);
	return rc;
}
