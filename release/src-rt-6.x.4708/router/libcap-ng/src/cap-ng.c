/* libcap-ng.c --
 * Copyright 2009-10, 2013, 2017, 2020-26 Red Hat Inc.
 * All Rights Reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; see the file COPYING.LIB. If not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor
 * Boston, MA 02110-1335, USA.
 *
 * Authors:
 *      Steve Grubb <sgrubb@redhat.com>
 */

#include "config.h"
#include "cap-ng.h"
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdio_ext.h>
#include <stdlib.h>
#include <limits.h>
#include <sys/prctl.h>
#include <pwd.h>
#include <grp.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <endian.h>
#include <byteswap.h>
#ifdef HAVE_PTHREAD_H
#include <pthread.h>	// For pthread_atfork
#endif
#ifdef HAVE_SYSCALL_H
#include <sys/syscall.h>
#endif
#ifdef HAVE_LINUX_SECUREBITS_H
#include <linux/securebits.h>
#endif
#ifdef HAVE_LINUX_MAGIC_H
#include <sys/vfs.h>
#include <linux/magic.h>
#endif

# define hidden __attribute__ ((visibility ("hidden")))
unsigned int last_cap hidden = 0;
/*
 * Some milestones of when things became available:
 * 2.6.24 kernel	XATTR_NAME_CAPS
 * 2.6.25 kernel	PR_CAPBSET_DROP, CAPABILITY_VERSION_2
 * 2.6.26 kernel	PR_SET_SECUREBITS, SECURE_*_LOCKED, VERSION_3
 * 3.5    kernel	PR_SET_NO_NEW_PRIVS
 * 4.3    kernel	PR_CAP_AMBIENT
 * 4.14   kernel	VFS_CAP_REVISION_3
 */
#ifdef PR_CAPBSET_DROP
static int HAVE_PR_CAPBSET_DROP = 0;
#endif
#ifdef PR_CAP_AMBIENT
static int HAVE_PR_CAP_AMBIENT = 0;
#endif

/* External syscall prototypes */
extern int capset(cap_user_header_t header, cap_user_data_t data);
extern int capget(cap_user_header_t header, const cap_user_data_t data);

// Local functions
static void update_bounding_set(capng_act_t action, unsigned int capability,
	unsigned int idx);
static void update_ambient_set(capng_act_t action, unsigned int capability,
	unsigned int idx);

// Local defines
#define MASK(x) (1U << (x))
#ifdef PR_CAPBSET_DROP
#define UPPER_MASK ~((~0U)<<(last_cap-31))
#else
// For v1 systems UPPER_MASK will never be used
#define UPPER_MASK (unsigned)(~0U)
#endif

// Re-define cap_valid so its uniform between V1 and V3
#undef cap_valid
#define cap_valid(x) ((x) <= last_cap)

// If we don't have the xattr library, then we can't
// compile-in file system capabilities
#if !defined(HAVE_ATTR_XATTR_H) && !defined (HAVE_SYS_XATTR_H)
#undef VFS_CAP_U32
#endif

#ifdef VFS_CAP_U32
 #ifdef HAVE_SYS_XATTR_H
   #include <sys/xattr.h>
 #else
  #ifdef HAVE_ATTR_XATTR_H
   #include <attr/xattr.h>
  #endif
 #endif
 #if __BYTE_ORDER == __BIG_ENDIAN
  #define FIXUP(x) bswap_32(x)
 #else
  #define FIXUP(x) (x)
 #endif
#endif

#ifndef _LINUX_CAPABILITY_VERSION_1
#define _LINUX_CAPABILITY_VERSION_1 0x19980330
#endif
#ifndef _LINUX_CAPABILITY_VERSION_2
#define _LINUX_CAPABILITY_VERSION_2 0x20071026
#endif
#ifndef _LINUX_CAPABILITY_VERSION_3
#define _LINUX_CAPABILITY_VERSION_3 0x20080522
#endif

// This public API went private in the 2.6.36 kernel - hope it never changes
#ifndef XATTR_CAPS_SUFFIX
#define XATTR_CAPS_SUFFIX "capability"
#endif
#ifndef XATTR_SECURITY_PREFIX
#define XATTR_SECURITY_PREFIX "security."
#endif
#ifndef XATTR_NAME_CAPS
#define XATTR_NAME_CAPS XATTR_SECURITY_PREFIX XATTR_CAPS_SUFFIX
#endif


/* Child processes can't get caps back */
#ifndef SECURE_NOROOT
#define SECURE_NOROOT                   0
#endif
#ifndef SECURE_NOROOT_LOCKED
#define SECURE_NOROOT_LOCKED            1  /* make bit-0 immutable */
#endif
/* Setuid apps run by uid 0 don't get caps back */
#ifndef SECURE_NO_SETUID_FIXUP
#define SECURE_NO_SETUID_FIXUP          2
#endif
#ifndef SECURE_NO_SETUID_FIXUP_LOCKED
#define SECURE_NO_SETUID_FIXUP_LOCKED   3  /* make bit-2 immutable */
#endif

#ifndef VFS_CAP_U32
#define VFS_CAP_U32 2
#endif

#if (VFS_CAP_U32 != 2)
#error VFS_CAP_U32 does not match the library, you need a new version
#endif

#if VFS_CAP_REVISION == VFS_CAP_REVISION_1
#define VFS_CAP_DEFAULT_WRITE_VERSION 1
#else
/* The kernel can promote a V2 namespace write to V3 and record its root. */
#define VFS_CAP_DEFAULT_WRITE_VERSION 2
#endif


// States: new, allocated, initted, updated, applied
typedef enum { CAPNG_NEW, CAPNG_ERROR, CAPNG_ALLOCATED, CAPNG_INIT,
	CAPNG_UPDATED, CAPNG_APPLIED } capng_states_t;

// Create an easy data struct out of the kernel definitions
typedef union {
	struct __user_cap_data_struct v1;
	struct __user_cap_data_struct v3[VFS_CAP_U32];
} cap_data_t;

// This struct keeps all state info
struct cap_ng
{
	int cap_ver;
	int vfs_cap_ver;
	struct __user_cap_header_struct hdr;
	cap_data_t data;
	capng_states_t state;
	uid_t rootid;  // Host endian; only the V3 xattr field is little endian
	__u32 bounds[VFS_CAP_U32];
	__u32 ambient[VFS_CAP_U32];
	unsigned char bounds_state_changed;
	gid_t *add_groups;
	size_t add_group_cnt;
};

// Global variables with per thread uniqueness
static __thread struct cap_ng m =	{ 1, 1,
					{0, 0},
					{ {0, 0, 0} },
					CAPNG_NEW, CAPNG_UNSET_ROOTID,
					{0, 0},
					{0, 0},
					0,
					NULL, 0 };

static void clear_staged_additional_groups(struct cap_ng *c)
{
	free(c->add_groups);
	c->add_groups = NULL;
	c->add_group_cnt = 0;
}

static inline void mark_bounding_set_changed(struct cap_ng *c)
{
	c->bounds_state_changed = 1;
}

static inline void clear_bounding_set_changed(struct cap_ng *c)
{
	c->bounds_state_changed = 0;
}

static int copy_staged_additional_groups(struct cap_ng *dst,
					 const struct cap_ng *src)
{
	size_t len;

	dst->add_groups = NULL;
	dst->add_group_cnt = 0;
	if (src->add_group_cnt == 0)
		return 0;

	len = src->add_group_cnt * sizeof(gid_t);
	dst->add_groups = malloc(len);
	if (dst->add_groups == NULL)
		return -1;

	memcpy(dst->add_groups, src->add_groups, len);
	dst->add_group_cnt = src->add_group_cnt;
	return 0;
}

static int gid_in_list(const gid_t *gids, size_t count, gid_t gid)
{
	size_t i;

	for (i = 0; i < count; i++) {
		if (gids[i] == gid)
			return 1;
	}
	return 0;
}

/*
 * get_passwd - resolve an account into private storage for a transition.
 * @uid: target user ID.
 * @pw: destination account record.
 *
 * Returns the allocated string buffer backing @pw, or NULL on lookup or
 * allocation failure. The caller must retain it until group setup is done.
 * getpwuid() storage can be overwritten by another thread's account lookup;
 * thread-local capability state does not protect that libc-owned storage.
 */
static char *get_passwd(uid_t uid, struct passwd *pw)
{
	long hint = sysconf(_SC_GETPW_R_SIZE_MAX);
	size_t size = hint > 0 ? (size_t)hint : 1024;

	for (;;) {
		struct passwd *result;
		char *buf = malloc(size);
		int rc;

		if (buf == NULL)
			return NULL;
		rc = getpwuid_r(uid, pw, buf, size, &result);
		if (rc == 0 && result != NULL)
			return buf;
		free(buf);
		if (rc != ERANGE) {
			errno = rc;
			return NULL;
		}
		/* NSS records can exceed the initial sysconf size suggestion. */
		if (size > SIZE_MAX / 2) {
			errno = ENOMEM;
			return NULL;
		}
		size *= 2;
	}
}

static int get_additional_groups(const struct passwd *pw, gid_t gid,
				 gid_t **gids, size_t *count)
{
	gid_t *list;
	int ngroups = 1;
	int rc;

	*gids = NULL;
	*count = 0;

	list = malloc(sizeof(gid_t));
	if (list == NULL)
		return -1;

	rc = getgrouplist(pw->pw_name, gid, list, &ngroups);
	if (rc == -1) {
		gid_t *tmp;

		tmp = realloc(list, sizeof(gid_t) * ngroups);
		if (tmp == NULL) {
			free(list);
			return -1;
		}
		list = tmp;
		rc = getgrouplist(pw->pw_name, gid, list, &ngroups);
	}
	if (rc == -1) {
		free(list);
		return -1;
	}

	*gids = list;
	*count = ngroups;
	return 0;
}

static int merge_additional_groups(const gid_t *base, size_t base_cnt,
		const gid_t *extra, size_t extra_cnt, gid_t **merged,
		size_t *merged_cnt)
{
	gid_t *list;
	size_t i, count = 0, total = base_cnt + extra_cnt;

	*merged = NULL;
	*merged_cnt = 0;
	if (total == 0)
		return 0;

	list = malloc(sizeof(gid_t) * total);
	if (list == NULL)
		return -1;

	for (i = 0; i < base_cnt; i++) {
		if (gid_in_list(list, count, base[i]) == 0)
			list[count++] = base[i];
	}
	for (i = 0; i < extra_cnt; i++) {
		if (gid_in_list(list, count, extra[i]) == 0)
			list[count++] = extra[i];
	}

	*merged = list;
	*merged_cnt = count;
	return 0;
}

/*
 * Reset the state so that init gets called to erase everything
 */
static void deinit(void)
{
	clear_staged_additional_groups(&m);
	m.state = CAPNG_NEW;
}

static inline int test_cap(unsigned int cap)
{
	// prctl returns 0 or 1 for valid caps, -1 otherwise
	return prctl(PR_CAPBSET_READ, cap) >= 0;
}

// The capability storage is fixed by VFS_CAP_U32
#define MAX_CAP_BITS (VFS_CAP_U32 * sizeof(__le32) * 8)
#define MAX_CAP_VALUE (MAX_CAP_BITS - 1)

static void init_lib(void) __attribute__ ((constructor));
static void init_lib(void)
{
	/* This is so that dynamic or static libraries don't re-init */
	static unsigned int run_once;

	if (__atomic_load_n(&run_once, __ATOMIC_ACQUIRE) == 2)
		return;
	if (!__sync_bool_compare_and_swap(&run_once, 0, 1)) {
		while (__atomic_load_n(&run_once, __ATOMIC_ACQUIRE) != 2)
			;
		return;
	}

#ifdef HAVE_PTHREAD_H
	pthread_atfork(NULL, NULL, deinit);
#endif
	// Detect last cap
	if (last_cap == 0) {
		int fd;

		// Try to read last cap from procfs
		fd = open("/proc/sys/kernel/cap_last_cap", O_RDONLY);
		if (fd >= 0) {
#ifdef HAVE_LINUX_MAGIC_H
			struct statfs st;
			// Bail out if procfs is invalid or fstatfs fails
			if (fstatfs(fd, &st) || st.f_type != PROC_SUPER_MAGIC)
				goto fail;
#endif
			char buf[8];
			int num = read(fd, buf, sizeof(buf) - 1);
			if (num > 0) {
				buf[num] = 0;
				errno = 0;
				unsigned int val = strtoul(buf, NULL, 10);
				if (errno == 0)
					last_cap = val;
			}
fail:
			close(fd);
		}
		if (last_cap >= MAX_CAP_BITS)
			last_cap = MAX_CAP_VALUE;
		// Run a binary search over capabilities
		if (last_cap == 0) {
			// starting with last_cap=MAX_CAP_BITS means we always know
			// that cap1 is invalid after the first iteration
			last_cap = MAX_CAP_BITS;
			unsigned int cap0 = 0, cap1 = MAX_CAP_BITS;

			while (cap0 < last_cap) {
				if (test_cap(last_cap))
					cap0 = last_cap;
				else
					cap1 = last_cap;

				last_cap = (cap0 + cap1) / 2U;
			}
		}
	}
	// Detect prctl options at runtime
#ifdef PR_CAPBSET_DROP
	errno = 0;
	prctl(PR_CAPBSET_READ, 0, 0, 0, 0);
	if (errno != EINVAL)
		HAVE_PR_CAPBSET_DROP = 1;
#endif
#ifdef PR_CAP_AMBIENT
	errno = 0;
	prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, CAP_CHOWN, 0, 0);
	if (errno != EINVAL)
		HAVE_PR_CAP_AMBIENT = 1;
#endif
	__atomic_store_n(&run_once, 2, __ATOMIC_RELEASE);
}

static void init(void)
{
	// This is so static libs get initialized
	init_lib();

	if (m.state != CAPNG_NEW)
		return;

	memset(&m.hdr, 0, sizeof(m.hdr));
	(void)capget(&m.hdr, NULL); // Returns -EINVAL
	if (m.hdr.version == _LINUX_CAPABILITY_VERSION_3 ||
		m.hdr.version == _LINUX_CAPABILITY_VERSION_2) {
		m.cap_ver = 3;
	} else if (m.hdr.version == _LINUX_CAPABILITY_VERSION_1) {
		m.cap_ver = 1;
	} else {
		m.state = CAPNG_ERROR;
		return;
	}

	m.vfs_cap_ver = VFS_CAP_DEFAULT_WRITE_VERSION;

	memset(&m.data, 0, sizeof(cap_data_t));
#ifdef HAVE_SYSCALL_H
	m.hdr.pid = (unsigned)syscall(__NR_gettid);
#else
	m.hdr.pid = (unsigned)getpid();
#endif
	m.rootid = CAPNG_UNSET_ROOTID;
	m.state = CAPNG_ALLOCATED;
}

void capng_clear(capng_select_t set)
{
	if (m.state == CAPNG_NEW)
		init();
	if (m.state == CAPNG_ERROR)
		return;

	if (set & CAPNG_SELECT_CAPS)
		memset(&m.data, 0, sizeof(cap_data_t));
#ifdef PR_CAPBSET_DROP
	if (HAVE_PR_CAPBSET_DROP) {
		if (set & CAPNG_SELECT_BOUNDS) {
			memset(m.bounds, 0, sizeof(m.bounds));
			mark_bounding_set_changed(&m);
		}
	}
#endif
#ifdef PR_CAP_AMBIENT
	if (HAVE_PR_CAP_AMBIENT) {
		if (set & CAPNG_SELECT_AMBIENT)
			memset(m.ambient, 0, sizeof(m.ambient));
	}
#endif
	m.state = CAPNG_INIT;
}

void capng_fill(capng_select_t set)
{
	if (m.state == CAPNG_NEW)
		init();
	if (m.state == CAPNG_ERROR)
		return;

	if (set & CAPNG_SELECT_CAPS) {
		if (m.cap_ver == 1) {
			m.data.v1.effective = 0x7FFFFFFFU;
			m.data.v1.permitted = 0x7FFFFFFFU;
			m.data.v1.inheritable = 0;
		} else {
			m.data.v3[0].effective = 0xFFFFFFFFU;
			m.data.v3[0].permitted = 0xFFFFFFFFU;
			m.data.v3[0].inheritable = 0;
			m.data.v3[1].effective = 0xFFFFFFFFU;
			m.data.v3[1].permitted = 0xFFFFFFFFU;
			m.data.v3[1].inheritable = 0;
		}
	}
#ifdef PR_CAPBSET_DROP
	if (HAVE_PR_CAPBSET_DROP) {
		if (set & CAPNG_SELECT_BOUNDS) {
			unsigned i;
			for (i=0; i<sizeof(m.bounds)/sizeof(__u32); i++)
				m.bounds[i] = 0xFFFFFFFFU;
			mark_bounding_set_changed(&m);
		}
	}
#endif
#ifdef PR_CAP_AMBIENT
	if (HAVE_PR_CAP_AMBIENT) {
		if (set & CAPNG_SELECT_AMBIENT) {
			unsigned i;
			for (i=0; i<sizeof(m.ambient)/sizeof(__u32); i++)
				m.ambient[i] = 0xFFFFFFFFU;
		}
	}
#endif
	m.state = CAPNG_INIT;
}

void capng_setpid(int pid)
{
	if (m.state == CAPNG_NEW)
		init();
	if (m.state == CAPNG_ERROR)
		return;

	m.hdr.pid = pid;
}

uid_t capng_get_rootid(void)
{
#ifdef VFS_CAP_REVISION_3
	return m.rootid;
#else
	return CAPNG_UNSET_ROOTID;
#endif
}

int capng_set_rootid(uid_t rootid)
{
#ifdef VFS_CAP_REVISION_3
	if (m.state == CAPNG_NEW)
		init();
	if (m.state == CAPNG_ERROR)
		return -1;

	m.rootid = rootid;
	/* An explicit root ID needs V3's additional on-disk field. */
	if (rootid == CAPNG_UNSET_ROOTID)
		m.vfs_cap_ver = 2;
	else
		m.vfs_cap_ver = 3;

	return 0;
#else
	return -1;
#endif
}

int capng_stage_additional_groups(const gid_t *gids, size_t count)
{
	gid_t *list = NULL;

	if (count && gids == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (count > NGROUPS_MAX) {
		errno = EINVAL;
		return -1;
	}

	if (count) {
		size_t len = count * sizeof(gid_t);

		list = malloc(len);
		if (list == NULL)
			return -1;
		memcpy(list, gids, len);
	}

	clear_staged_additional_groups(&m);
	m.add_groups = list;
	m.add_group_cnt = count;
	return 0;
}

#if defined(PR_CAPBSET_DROP) || defined(PR_CAP_AMBIENT)
static int target_is_current_thread(void)
{
	if (m.hdr.pid == 0)
		return 1;
#ifdef HAVE_SYSCALL_H
	return m.hdr.pid == (int)syscall(__NR_gettid);
#else
	/* A process ID alone cannot identify the calling thread. */
	return 0;
#endif
}
#endif

#ifdef PR_CAPBSET_DROP
static int get_bounding_set(void)
{
	char buf[64];
	FILE *f;
	int rc;

	snprintf(buf, sizeof(buf), "/proc/%d/status", m.hdr.pid ? m.hdr.pid :
#ifdef HAVE_SYSCALL_H
		(int)syscall(__NR_gettid));
#else
		(int)getpid());
#endif
	f = fopen(buf, "re");
	rc = errno;
	if (f) {
		__fsetlocking(f, FSETLOCKING_BYCALLER);
		while (fgets(buf, sizeof(buf), f)) {
			if (strncmp(buf, "CapB", 4))
				continue;
			int num = sscanf(buf, "CapBnd:  %08x%08x",
			       &m.bounds[1], &m.bounds[0]);
			fclose(f);
			if (num != 2)
				return -1;
			clear_bounding_set_changed(&m);
			return 0;
		}
		/* Missing metadata is not evidence about the calling thread. */
		rc = ferror(f) ? EIO : ENODATA;
		fclose(f);
	}
	/* prctl queries the caller, never the PID selected by capng_setpid. */
	if (!target_is_current_thread()) {
		errno = rc;
		return -1;
	}
	// Might be in a container with no procfs - do it the hard way
	memset(m.bounds, 0, sizeof(m.bounds));
	unsigned int i = 0;
	do {
		rc = prctl(PR_CAPBSET_READ, i, 0, 0, 0);
		if (rc < 0)
			return -1;

		// Just add set bits
		if (rc)
			update_bounding_set(CAPNG_ADD, i%32, i>>5);
		i++;
	} while (cap_valid(i));

	clear_bounding_set_changed(&m);
	return 0;
}
#endif

#ifdef PR_CAP_AMBIENT
static int get_ambient_set(void)
{
	char buf[64];
	FILE *f;
	int rc;

	snprintf(buf, sizeof(buf), "/proc/%d/status", m.hdr.pid ? m.hdr.pid :
#ifdef HAVE_SYSCALL_H
		(int)syscall(__NR_gettid));
#else
		(int)getpid());
#endif
	f = fopen(buf, "re");
	rc = errno;
	if (f) {
		__fsetlocking(f, FSETLOCKING_BYCALLER);
		while (fgets(buf, sizeof(buf), f)) {
			if (strncmp(buf, "CapA", 4))
				continue;
			int num = sscanf(buf, "CapAmb:  %08x%08x",
			       &m.ambient[1], &m.ambient[0]);
			fclose(f);
			if (num != 2)
				return -1;
			return 0;
		}
		rc = ferror(f) ? EIO : ENODATA;
		fclose(f);
	}
	/* prctl queries the caller, never the PID selected by capng_setpid. */
	if (!target_is_current_thread()) {
		errno = rc;
		return -1;
	}
	// Might be in a container with no procfs - do it the hard way
	memset(m.ambient, 0, sizeof(m.ambient));
	unsigned int i = 0;
	do {
		rc = prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, i, 0, 0);
		if (rc < 0)
			return -1;

		// Just add set bits
		if (rc)
			update_ambient_set(CAPNG_ADD, i%32, i>>5);
		i++;
	} while (cap_valid(i));

	return 0;
}
#endif

/* A failed read is recoverable, unlike an initialization failure. Erase all
 * sets before returning to the unread state: a later partial clear or fill
 * must not make data from the previous or incomplete snapshot usable again.
 */
static void invalidate_process_caps(void)
{
	memset(&m.data, 0, sizeof(m.data));
	memset(m.bounds, 0, sizeof(m.bounds));
	memset(m.ambient, 0, sizeof(m.ambient));
	clear_bounding_set_changed(&m);
	m.state = CAPNG_ALLOCATED;
}

/*
 * Returns 0 on success and -1 on failure
 */
int capng_get_caps_process(void)
{
	int rc;

	if (m.state == CAPNG_NEW)
		init();
	if (m.state == CAPNG_ERROR)
		return -1;

	rc = capget((cap_user_header_t)&m.hdr, (cap_user_data_t)&m.data);
	if (rc < 0) {
		invalidate_process_caps();
		return rc;
	}
	if (rc == 0) {
		m.state = CAPNG_INIT;
#ifdef PR_CAPBSET_DROP
		if (HAVE_PR_CAPBSET_DROP) {
			rc = get_bounding_set();
			if (rc < 0) {
				invalidate_process_caps();
				return rc;
			}
		}
#endif
#ifdef PR_CAP_AMBIENT
		if (HAVE_PR_CAP_AMBIENT) {
			rc = get_ambient_set();
			if (rc < 0)
				invalidate_process_caps();
		}
#endif
	}

	return rc;
}

#ifdef VFS_CAP_U32
#ifdef VFS_CAP_REVISION_3
static int load_data(const struct vfs_ns_cap_data *filedata, int size)
#else
static int load_data(const struct vfs_cap_data *filedata, int size)
#endif
{
	unsigned int i, magic, words;

	if (m.cap_ver == 1)
		return -1;	// Should never get here but just in case

	magic = FIXUP(filedata->magic_etc);
	switch (magic & VFS_CAP_REVISION_MASK)
	{
		case VFS_CAP_REVISION_1:
			if (size != XATTR_CAPS_SZ_1)
				return -1;
			/* Modern kernels require V2 or V3 for xattr writes. */
			m.vfs_cap_ver = VFS_CAP_DEFAULT_WRITE_VERSION;
			words = 1;
			break;
		case VFS_CAP_REVISION_2:
			m.vfs_cap_ver = 2;
			if (size != XATTR_CAPS_SZ_2)
				return -1;
			words = VFS_CAP_U32;
			break;
#ifdef VFS_CAP_REVISION_3
		case VFS_CAP_REVISION_3:
			m.vfs_cap_ver = 3;
			if (size != XATTR_CAPS_SZ_3)
				return -1;
			words = VFS_CAP_U32;
			break;
#endif
		default:
			return -1;
	}

	/*
	 * Revision 1 contains only data[0]. Clear fields omitted by older
	 * formats before copying the number of words validated above.
	 */
	memset(&m.data, 0, sizeof(m.data));
	m.rootid = CAPNG_UNSET_ROOTID;
	for (i = 0; i < words; i++) {
		m.data.v3[i].permitted = FIXUP(filedata->data[i].permitted);
		m.data.v3[i].inheritable = FIXUP(filedata->data[i].inheritable);
		if (magic & VFS_CAP_FLAGS_EFFECTIVE)
			m.data.v3[i].effective = m.data.v3[i].permitted |
						m.data.v3[i].inheritable;
	}
#ifdef VFS_CAP_REVISION_3
	if (size == XATTR_CAPS_SZ_3) {
	    struct vfs_ns_cap_data *d = (struct vfs_ns_cap_data *)filedata;
	    m.rootid = FIXUP(d->rootid);
	}
#endif
	return 0;
}
#endif

int capng_get_caps_fd(int fd)
{
#ifndef VFS_CAP_U32
	return -1;
#else
	int rc, saved_ver;
	cap_data_t saved_data;
	uid_t saved_rootid;
#ifdef VFS_CAP_REVISION_3
	struct vfs_ns_cap_data filedata = { 0 };
#else
	struct vfs_cap_data filedata = { 0 };
#endif
	if (m.state == CAPNG_NEW)
		init();
	if (m.state == CAPNG_ERROR)
		return -1;

	rc = fgetxattr(fd, XATTR_NAME_CAPS, &filedata, sizeof(filedata));
	if (rc < 0)
		return -1;
	if (rc == 0) {
		errno = EINVAL;
		return -1;
	}

	/*
	 * A malformed xattr describes one file, not this thread. Leave the
	 * previous state in place, as for a file without capabilities, so a
	 * scan can continue with the next file. Entering CAPNG_ERROR here
	 * would make every later call in this thread fail, and filecap would
	 * silently stop reporting capabilities for the rest of its walk.
	 */
	saved_data = m.data;
	saved_ver = m.vfs_cap_ver;
	saved_rootid = m.rootid;
	rc = load_data(&filedata, rc);
	if (rc == 0)
		m.state = CAPNG_INIT;
	else {
		m.data = saved_data;
		m.vfs_cap_ver = saved_ver;
		m.rootid = saved_rootid;
		errno = EINVAL;
	}

	return rc;
#endif
}

static void v1_update(capng_act_t action, unsigned int capability, __u32 *data)
{
	if (action == CAPNG_ADD)
		*data |= MASK(capability);
	else
		*data &= ~(MASK(capability));
}

static void update_effective(capng_act_t action, unsigned int capability,
	unsigned int idx)
{
	if (action == CAPNG_ADD)
		m.data.v3[idx].effective |= MASK(capability);
	else
		m.data.v3[idx].effective &= ~(MASK(capability));
}

static void update_permitted(capng_act_t action, unsigned int capability,
	unsigned int idx)
{
	if (action == CAPNG_ADD)
		m.data.v3[idx].permitted |= MASK(capability);
	else
		m.data.v3[idx].permitted &= ~(MASK(capability));
}

static void update_inheritable(capng_act_t action, unsigned int capability,
	unsigned int idx)
{
	if (action == CAPNG_ADD)
		m.data.v3[idx].inheritable |= MASK(capability);
	else
		m.data.v3[idx].inheritable &= ~(MASK(capability));
}

static void update_bounding_set(capng_act_t action, unsigned int capability,
	unsigned int idx)
{
#ifdef PR_CAPBSET_DROP
	if (HAVE_PR_CAPBSET_DROP) {
		if (action == CAPNG_ADD)
			m.bounds[idx] |= MASK(capability);
		else
			m.bounds[idx] &= ~(MASK(capability));
	}
#endif
}

static void update_ambient_set(capng_act_t action, unsigned int capability,
	unsigned int idx)
{
#ifdef PR_CAP_AMBIENT
	if (HAVE_PR_CAP_AMBIENT) {
		if (action == CAPNG_ADD)
			m.ambient[idx] |= MASK(capability);
		else
			m.ambient[idx] &= ~(MASK(capability));
	}
#endif
}

int capng_update(capng_act_t action, capng_type_t type, unsigned int capability)
{
	// Before updating, we expect that the data is initialized to something
	if (m.state < CAPNG_INIT)
		return -1;
	if (!cap_valid(capability)) {
		errno = EINVAL;
		return -1;
	}

	if (m.cap_ver == 1) {
		if (CAPNG_EFFECTIVE & type)
			v1_update(action, capability, &m.data.v1.effective);
		if (CAPNG_PERMITTED & type)
			v1_update(action, capability, &m.data.v1.permitted);
		if (CAPNG_INHERITABLE & type)
			v1_update(action, capability, &m.data.v1.inheritable);
	} else {
		unsigned int idx;

		if (capability > 31) {
			idx = capability>>5;
			capability %= 32;
		} else
			idx = 0;

		if (CAPNG_EFFECTIVE & type)
			update_effective(action, capability, idx);
		if (CAPNG_PERMITTED & type)
			update_permitted(action, capability, idx);
		if (CAPNG_INHERITABLE & type)
			update_inheritable(action, capability, idx);
		if (CAPNG_BOUNDING_SET & type)
			update_bounding_set(action, capability, idx);
		if (CAPNG_AMBIENT & type)
			update_ambient_set(action, capability, idx);
	}
	if (CAPNG_BOUNDING_SET & type)
		mark_bounding_set_changed(&m);

	m.state = CAPNG_UPDATED;
	return 0;
}

/*
 * capng_update_list - add or drop a counted list of capabilities.
 * @action: CAPNG_ADD or CAPNG_DROP.
 * @type: capability sets to update.
 * @capabilities: capability numbers, read only up to @count.
 * @count: number of entries in @capabilities.
 *
 * Unlike capng_updatev, the length is explicit and every entry is checked
 * before any state changes, so a rejected list leaves the staged sets as
 * they were. Returns 0 on success, -1 on failure.
 */
int capng_update_list(capng_act_t action, capng_type_t type,
		      const unsigned int *capabilities, size_t count)
{
	size_t i;

	if (m.state < CAPNG_INIT)
		return -1;
	if (count && capabilities == NULL) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < count; i++) {
		if (!cap_valid(capabilities[i])) {
			errno = EINVAL;
			return -1;
		}
	}
	for (i = 0; i < count; i++) {
		if (capng_update(action, type, capabilities[i]))
			return -1;
	}
	return 0;
}

int capng_updatev(capng_act_t action, capng_type_t type,
                unsigned int capability, ...)
{
	int rc;
	unsigned int cap;
	va_list ap;

	rc = capng_update(action, type, capability);
	if (rc)
		return rc;
	va_start(ap, capability);
	cap = va_arg(ap, unsigned int);
	while (cap_valid(cap)) {
		rc = capng_update(action, type, cap);
		if (rc)
			break;
		cap = va_arg(ap, unsigned int);
	}
	va_end(ap);

	// See if planned exit or invalid
	if (cap == (unsigned)-1)
		rc = 0;
	else {
		rc = -1;
		errno = EINVAL;
	}

	return rc;
}

int capng_apply(capng_select_t set)
{
	int rc = 0;

	// Before updating, we expect that the data is initialized to something
	if (m.state < CAPNG_INIT)
		return -1;
	if (set == 0) {
		errno = EINVAL;
		return -1;
	}

	if (set & CAPNG_SELECT_BOUNDS) {
#ifdef PR_CAPBSET_DROP
		if (HAVE_PR_CAPBSET_DROP) {
			struct cap_ng state;
			memcpy(&state, &m, sizeof(state)); /* save state */
			if (capng_get_caps_process()) {
				/*
				 * The failed probe replaced the staged
				 * sets. Restore the caller's policy, then
				 * continue like the other bounding
				 * failures so the remaining sets still
				 * drop.
				 */
				memcpy(&m, &state, sizeof(m));
				rc = -9;
				goto try_caps;
			}
			if (capng_have_capability(CAPNG_EFFECTIVE,
						  CAP_SETPCAP)) {
				unsigned int i;
				/* restore state */
				memcpy(&m, &state, sizeof(m));
				for (i=0; i <= last_cap; i++) {
					if (capng_have_capability(
						CAPNG_BOUNDING_SET, i) == 0) {
						if (prctl(PR_CAPBSET_DROP, i,
							  0, 0, 0) <0) {
							rc = -2;
							goto try_caps;
						}
					}
				}
				if (get_bounding_set() < 0) {
					rc = -3;
					goto try_caps;
				}
				clear_bounding_set_changed(&m);
				m.state = CAPNG_APPLIED;
			} else {
				/* restore state */
				memcpy(&m, &state, sizeof(m));
				rc = -4;
				goto try_caps;
			}
		}
#endif
	}

	// Try caps is here so that if someone had SELECT_BOTH and we blew up
	// doing the bounding set, we at least try to set any capabilities
	// before returning in case the caller also doesn't bother checking
	// the return code.
try_caps:
	if (set & CAPNG_SELECT_CAPS) {
		if (capset((cap_user_header_t)&m.hdr,
				(cap_user_data_t)&m.data) == 0)
			m.state = CAPNG_APPLIED;
		else
			rc = -5;
	}

	// Most programs do not and should not mess with ambient capabilities.
	// Instead of returning here if rc is set, we'll let it try to
	// do something with ambient capabilities in hopes that it's lowering
	// capabilities. Again, this is for people that don't check their
	// return codes.
	//
	// Do ambient last so that inheritable and permitted are set by the
	// time we get here.
	if (set & CAPNG_SELECT_AMBIENT) {
#ifdef PR_CAP_AMBIENT
		if (HAVE_PR_CAP_AMBIENT) {
			if (capng_have_capabilities(CAPNG_SELECT_AMBIENT) ==
								CAPNG_NONE) {
				if (prctl(PR_CAP_AMBIENT,
					  PR_CAP_AMBIENT_CLEAR_ALL,
					  0, 0, 0) < 0) {
					rc = -6;
					goto out;
				}
			} else {
				unsigned int i;

				// Clear them all
				if (prctl(PR_CAP_AMBIENT,
					  PR_CAP_AMBIENT_CLEAR_ALL,
					  0, 0, 0) < 0) {
					rc = -7;
					goto out;
				}
				for (i=0; i <= last_cap; i++) {
					if (capng_have_capability(
						CAPNG_AMBIENT, i))
						if (prctl(PR_CAP_AMBIENT,
							  PR_CAP_AMBIENT_RAISE,
							  i, 0, 0) < 0) {
							rc = -8;
							goto out;
						}
				}
			}
			m.state = CAPNG_APPLIED;
		}
#endif
	}
out:
	return rc;
}

#ifdef VFS_CAP_U32
#ifdef VFS_CAP_REVISION_3
static int save_data(struct vfs_ns_cap_data *filedata, int *size)
#else
static int save_data(struct vfs_cap_data *filedata, int *size)
#endif
{
	// Now stuff the data structures
	if (m.vfs_cap_ver == 1) {
		filedata->data[0].permitted = FIXUP(m.data.v1.permitted);
		filedata->data[0].inheritable = FIXUP(m.data.v1.inheritable);
		filedata->magic_etc = FIXUP(VFS_CAP_REVISION_1 |
			(m.data.v1.effective ? VFS_CAP_FLAGS_EFFECTIVE : 0));
		*size = XATTR_CAPS_SZ_1;
	} else if (m.vfs_cap_ver == 2 || m.vfs_cap_ver == 3) {
		int eff;

		if (m.data.v3[0].effective || m.data.v3[1].effective)
			eff = VFS_CAP_FLAGS_EFFECTIVE;
		else
			eff = 0;
		filedata->data[0].permitted = FIXUP(m.data.v3[0].permitted);
		filedata->data[0].inheritable = FIXUP(m.data.v3[0].inheritable);
		filedata->data[1].permitted = FIXUP(m.data.v3[1].permitted);
		filedata->data[1].inheritable = FIXUP(m.data.v3[1].inheritable);
#ifdef VFS_CAP_REVISION_3
		/*
		 * V3 adds rootid to the V2 capability words. Its revision, rootid,
		 * and 24-byte size must be written together as one xattr format.
		 */
		if (m.vfs_cap_ver == 3) {
			filedata->magic_etc = FIXUP(VFS_CAP_REVISION_3 | eff);
			filedata->rootid = FIXUP(m.rootid);
			*size = XATTR_CAPS_SZ_3;
		} else
#endif
		{
			filedata->magic_etc = FIXUP(VFS_CAP_REVISION_2 | eff);
			*size = XATTR_CAPS_SZ_2;
		}
	}

	return 0;
}
#endif

int capng_apply_caps_fd(int fd)
{
#ifndef VFS_CAP_U32
	return -1;
#else
	int rc, size = 0;
#ifdef VFS_CAP_REVISION_3
	struct vfs_ns_cap_data filedata;
#else
	struct vfs_cap_data filedata;
#endif
	struct stat buf;

	// Before updating, we expect that the data is initialized to something
	if (m.state < CAPNG_INIT)
		return -1;

	if (fstat(fd, &buf) != 0)
		return -1;
	if (S_ISLNK(buf.st_mode) || !S_ISREG(buf.st_mode)) {
		errno = EINVAL;
		return -1;
	}
	if (capng_have_capabilities(CAPNG_SELECT_CAPS) == CAPNG_NONE &&
		m.data.v3[0].permitted == 0 &&
		m.data.v3[0].inheritable == 0 &&
		(m.vfs_cap_ver == 1 ||
		 (m.data.v3[1].permitted == 0 &&
		  m.data.v3[1].inheritable == 0)))
		rc = fremovexattr(fd, XATTR_NAME_CAPS);
	else {
		if (save_data(&filedata, &size)) {
			m.state = CAPNG_ERROR;
			errno = EINVAL;
			return -2;
		}
		rc = fsetxattr(fd, XATTR_NAME_CAPS, &filedata, size, 0);
	}

	if (rc == 0)
		m.state = CAPNG_APPLIED;

	return rc;
#endif
}

/*
 * Every flag capng_change_id implements. Keep this private: a mask in the
 * header would be compiled into callers and go stale when flags are added.
 */
#define CHANGE_ID_KNOWN_FLAGS (CAPNG_DROP_SUPP_GRP | CAPNG_CLEAR_BOUNDING | \
	CAPNG_INIT_SUPP_GRP | CAPNG_CLEAR_AMBIENT | \
	CAPNG_APPLY_STAGED_GROUPS | CAPNG_APPLY_BOUNDING | \
	CAPNG_SET_NO_NEW_PRIVS)

// Change uids keeping/removing only certain capabilities
enum {
	TMP_SETPCAP_E = 1 << 0,
	TMP_SETPCAP_P = 1 << 1,
	TMP_SETUID_E  = 1 << 2,
	TMP_SETUID_P  = 1 << 3,
	TMP_SETGID_E  = 1 << 4,
	TMP_SETGID_P  = 1 << 5,
};

/*
 * drop_transition_caps - remove the capabilities capng_change_id added.
 * @tmp_caps: TMP_* bits recording which staged bits were not requested.
 *
 * Only bits the caller did not stage are removed, so requested SETUID,
 * SETGID, or SETPCAP bits survive the transition.
 * Returns 0 on success, -1 if a bit could not be removed.
 */
static const struct {
	unsigned int bit;
	capng_type_t type;
	unsigned int capability;
} transition_caps[] = {
	{ TMP_SETPCAP_E, CAPNG_EFFECTIVE, CAP_SETPCAP },
	{ TMP_SETPCAP_P, CAPNG_PERMITTED, CAP_SETPCAP },
	{ TMP_SETUID_E, CAPNG_EFFECTIVE, CAP_SETUID },
	{ TMP_SETUID_P, CAPNG_PERMITTED, CAP_SETUID },
	{ TMP_SETGID_E, CAPNG_EFFECTIVE, CAP_SETGID },
	{ TMP_SETGID_P, CAPNG_PERMITTED, CAP_SETGID },
};

/*
 * add_transition_cap - stage one capability the transition needs.
 * @tmp_caps: TMP_* bits recording what this function staged.
 * @bit: TMP_* bit for @type and @capability.
 * @type: CAPNG_EFFECTIVE or CAPNG_PERMITTED.
 * @capability: capability to stage if the caller did not request it.
 *
 * The bit is recorded only after staging succeeds, so it can be undone.
 * Returns 0 on success, -1 if the capability could not be staged.
 */
static int add_transition_cap(unsigned int *tmp_caps, unsigned int bit,
			      capng_type_t type, unsigned int capability)
{
	if (capng_have_capability(type, capability))
		return 0;
	if (capng_update(CAPNG_ADD, type, capability))
		return -1;
	*tmp_caps |= bit;
	return 0;
}

static int drop_transition_caps(unsigned int tmp_caps)
{
	size_t i;
	int rc = 0;

	for (i = 0; i < sizeof(transition_caps) / sizeof(transition_caps[0]);
	     i++) {
		if (!(tmp_caps & transition_caps[i].bit))
			continue;
		if (capng_update(CAPNG_DROP, transition_caps[i].type,
				 transition_caps[i].capability))
			rc = -1;
	}
	return rc;
}

int capng_change_id(int uid, int gid, capng_flags_t flag)
{
	unsigned int tmp_caps = 0;
	int rc, ret;
	struct passwd pw;
	char *pw_buf = NULL;
	gid_t *gids = NULL, *merged = NULL;
	size_t gid_cnt = 0, merged_cnt = 0;

	// Before updating, we expect that the data is initialized to something
	if (m.state < CAPNG_INIT) {
		ret = -1;
		goto out;
	}
	/*
	 * Reject flags this release does not implement before changing
	 * anything. Ignoring one would report success without the requested
	 * protection, for example a program built against a newer header
	 * that asks a future flag to harden the process.
	 */
	if ((unsigned int)flag & ~(unsigned int)CHANGE_ID_KNOWN_FLAGS) {
		errno = EINVAL;
		ret = -19;
		goto out;
	}
	// Validate mutually exclusive staged-group combinations up front.
	if ((flag & CAPNG_APPLY_STAGED_GROUPS) &&
			(flag & CAPNG_DROP_SUPP_GRP)) {
		ret = -12;
		goto out;
	}
	// Validate mutually exclusive bounding-set operations up front.
	if ((flag & CAPNG_APPLY_BOUNDING) &&
			(flag & CAPNG_CLEAR_BOUNDING)) {
		ret = -17;
		goto out;
	}
	// Staged application only makes sense when a list was staged earlier.
	if ((flag & CAPNG_APPLY_STAGED_GROUPS) && m.add_group_cnt == 0) {
		ret = -13;
		goto out;
	}

	/*
	 * DROP overrides INIT even when gid == -1 makes DROP a no-op.
	 * Resolve this before requesting SETGID or looking up the account.
	 */
	if (flag & CAPNG_DROP_SUPP_GRP)
		flag &= ~CAPNG_INIT_SUPP_GRP;

	// Make sure the temporary transition caps we may need are present.
#ifdef PR_CAPBSET_DROP
	if (HAVE_PR_CAPBSET_DROP) {
		// If newer kernel, we need setpcap to change the bounding set
		if ((flag & CAPNG_CLEAR_BOUNDING) ||
				((flag & CAPNG_APPLY_BOUNDING) &&
				m.bounds_state_changed)) {
			if (add_transition_cap(&tmp_caps, TMP_SETPCAP_E,
					       CAPNG_EFFECTIVE, CAP_SETPCAP) ||
			    add_transition_cap(&tmp_caps, TMP_SETPCAP_P,
					       CAPNG_PERMITTED, CAP_SETPCAP)) {
				ret = -3;
				goto out;
			}
		}
	}
#endif
	/*
	 * Supplementary groups need SETGID even when the primary gid stays
	 * unchanged. Keep it through the intermediate capset, then remove only
	 * the bits added here so caller-requested permitted bits survive.
	 */
	if (gid != -1 || (flag & CAPNG_APPLY_STAGED_GROUPS) ||
	    ((flag & CAPNG_INIT_SUPP_GRP) && uid != -1)) {
		if (add_transition_cap(&tmp_caps, TMP_SETGID_E,
				       CAPNG_EFFECTIVE, CAP_SETGID) ||
		    add_transition_cap(&tmp_caps, TMP_SETGID_P,
				       CAPNG_PERMITTED, CAP_SETGID)) {
			ret = -3;
			goto out;
		}
	}
	if (uid != -1) {
		if (add_transition_cap(&tmp_caps, TMP_SETUID_E,
				       CAPNG_EFFECTIVE, CAP_SETUID) ||
		    add_transition_cap(&tmp_caps, TMP_SETUID_P,
				       CAPNG_PERMITTED, CAP_SETUID)) {
			ret = -3;
			goto out;
		}
	}

	// Enable keepcaps before changing credentials so final caps survive.
	if (prctl(PR_SET_KEEPCAPS, 1, 0, 0, 0) < 0) {
		ret = -2;
		goto out;
	}

	// Apply the temporary working set before touching ids or groups.
	rc = capng_apply(CAPNG_SELECT_CAPS);
	if (rc < 0) {
		ret = -3;
		goto err_out;
	}

	// If we are clearing ambient, only clear since its applied at the end
	if (flag & CAPNG_CLEAR_AMBIENT)
		capng_clear(CAPNG_SELECT_AMBIENT);

	// Clear bounding set if needed while we have CAP_SETPCAP
	if (flag & CAPNG_CLEAR_BOUNDING) {
		capng_clear(CAPNG_SELECT_BOUNDS);
		rc = capng_apply(CAPNG_SELECT_BOUNDS);
		if (rc) {
			ret = -8;
			goto err_out;
		}
	}
	// Apply a caller-prepared bounding set only when it is explicitly dirty
	if ((flag & CAPNG_APPLY_BOUNDING) && m.bounds_state_changed) {
		rc = capng_apply(CAPNG_SELECT_BOUNDS);
		if (rc) {
			ret = -8;
			goto err_out;
		}
	}

	// Change gid before supplemental groups so kernel permission checks
	// see the target primary group.
	if (gid != -1) {
		rc = setresgid(gid, gid, gid);
		if (rc) {
			ret = -4;
			goto err_out;
		}
	}

	// Resolve the passwd entry once when natural group setup is requested.
	if ((flag & CAPNG_INIT_SUPP_GRP) && uid != -1) {
		pw_buf = get_passwd(uid, &pw);
		if (pw_buf == NULL) {
			ret = -10;
			goto err_out;
		}
	}

	// There are four supplemental/additional group modes:
	// init+staged merge, init only, drop only, or staged only.
	if ((flag & CAPNG_INIT_SUPP_GRP) &&
			(flag & CAPNG_APPLY_STAGED_GROUPS)) {
		if (uid != -1) {
			gid_t base_gid = gid != -1 ? (gid_t)gid : pw.pw_gid;

			// Build the natural target account group list first.
			rc = get_additional_groups(&pw, base_gid, &gids,
						   &gid_cnt);
			if (rc) {
				ret = -15;
				goto err_out;
			}
		}
		// Then append staged gids without duplicates and apply the result.
		rc = merge_additional_groups(gids, gid_cnt, m.add_groups,
					m.add_group_cnt, &merged,
					&merged_cnt);
		if (rc) {
			ret = -16;
			goto err_out;
		}
		if (setgroups(merged_cnt, merged)) {
			ret = -14;
			goto err_out;
		}
	} else if ((flag & CAPNG_INIT_SUPP_GRP) && uid != -1) {
		gid_t base_gid = gid != -1 ? (gid_t)gid : pw.pw_gid;

		// Preserve the long-standing initgroups-only behavior.
		if (initgroups(pw.pw_name, base_gid)) {
			ret = -5;
			goto err_out;
		}
	} else if ((flag & CAPNG_DROP_SUPP_GRP) && gid != -1) {
		// Drop all supplemental groups for the target identity.
		if (setgroups(0, NULL)) {
			ret = -11;
			goto err_out;
		}
	} else if (flag & CAPNG_APPLY_STAGED_GROUPS) {
		// Apply exactly the caller-staged gid list.
		if (setgroups(m.add_group_cnt, m.add_groups)) {
			ret = -14;
			goto err_out;
		}
	}

	// Change uid
	if (uid != -1) {
		rc = setresuid(uid, uid, uid);
		if (rc) {
			ret = -6;
			goto err_out;
		}
	}

	// Credential changes are complete, so disable keepcaps again.
	rc = prctl(PR_SET_KEEPCAPS, 0, 0, 0, 0);
	if (rc < 0) {
		ret = -7;
		goto out;
	}

	// Drop the temporary transition caps and install the final sets.
	if (drop_transition_caps(tmp_caps)) {
		ret = -9;
		goto out;
	}
	tmp_caps = 0;
	rc = capng_apply(CAPNG_SELECT_CAPS|CAPNG_SELECT_AMBIENT);
	if (rc < 0) {
		ret = -9;
		goto out;
	}

	/*
	 * Set NoNewPrivileges last, once every credential and capability
	 * change has settled. It can never be cleared, so a failure earlier
	 * in the transition must not leave it set, and nothing above relies
	 * on gaining privileges through exec.
	 */
	if (flag & CAPNG_SET_NO_NEW_PRIVS) {
#ifdef PR_SET_NO_NEW_PRIVS
		if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) {
			ret = -18;
			goto out;
		}
#else
		errno = EINVAL;
		ret = -18;
		goto out;
#endif
	}

	ret = 0;
	goto out;

err_out:
	prctl(PR_SET_KEEPCAPS, 0, 0, 0, 0);
out:
	/*
	 * On failure, remove the temporary transition caps from the staged
	 * state as well. Otherwise a caller that continues after the error
	 * and calls capng_apply() would install SETUID, SETGID, or SETPCAP
	 * that it never requested. The kernel credentials are not rolled
	 * back; callers should still treat a failure as fatal.
	 */
	if (ret) {
		// Report the original failure even if cleanup also fails.
		int cleanup = drop_transition_caps(tmp_caps);

		(void)cleanup;
	}
	// Staged gids are one-shot state, so always clear them before return.
	free(pw_buf);
	free(gids);
	free(merged);
	clear_staged_additional_groups(&m);
	return ret;
}

int capng_lock(void)
{
	int rc = 0;

#if defined(PR_GET_SECUREBITS) && defined(PR_SET_SECUREBITS)
	int securebits;
	unsigned int locked;

	securebits = prctl(PR_GET_SECUREBITS, 0UL, 0UL, 0UL, 0UL);
	if (securebits < 0) {
		rc = -1;
	} else {
		/*
		 * PR_SET_SECUREBITS replaces the complete word. Preserve bits set
		 * by the caller, including policy bits added by newer kernels.
		 */
		locked = (unsigned int)securebits |
			1U << SECURE_NOROOT |
			1U << SECURE_NOROOT_LOCKED |
			1U << SECURE_NO_SETUID_FIXUP |
			1U << SECURE_NO_SETUID_FIXUP_LOCKED;
		if (locked != (unsigned int)securebits &&
			prctl(PR_SET_SECUREBITS, (unsigned long)locked,
						0UL, 0UL, 0UL) < 0)
			rc = -1;
	}
#endif
#ifdef PR_SET_NO_NEW_PRIVS
	if (prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL) < 0)
		rc += -2;
#endif
	return rc;
}

// -1 - error, 0 - no caps, 1 partial caps, 2 full caps
capng_results_t capng_have_capabilities(capng_select_t set)
{
	int empty = 0, full = 0;
	int bounds_supported = 0, ambient_supported = 0;

#ifdef PR_CAPBSET_DROP
	bounds_supported = HAVE_PR_CAPBSET_DROP;
#endif
#ifdef PR_CAP_AMBIENT
	ambient_supported = HAVE_PR_CAP_AMBIENT;
#endif

	// First, try to init with current set
	if (m.state < CAPNG_INIT) {
		if (capng_get_caps_process())
			return CAPNG_FAIL;
	}

	// If we still don't have anything, error out
	if (m.state < CAPNG_INIT)
		return CAPNG_FAIL;

	if (set & CAPNG_SELECT_CAPS) {
		if (m.cap_ver == 1) {
			if (m.data.v1.effective == 0)
				empty = 1;
			// after fill, 30 bits starts from upper to lower
			else if (m.data.v1.effective == 0x7FFFFFFFU)
				full = 1;
			// actual capabilities read from system
			else if (m.data.v1.effective == 0xFFFFFEFFU)
				full = 1;
			else
				return CAPNG_PARTIAL;
		} else {
			if (m.data.v3[0].effective == 0)
				empty = 1;
			else if (m.data.v3[0].effective == 0xFFFFFFFFU)
				full = 1;
			else
				return CAPNG_PARTIAL;
			if ((m.data.v3[1].effective & UPPER_MASK) == 0 && !full)
				empty = 1;
			else if ((m.data.v3[1].effective & UPPER_MASK) ==
						UPPER_MASK && !empty)
				full = 1;
			else
				return CAPNG_PARTIAL;
		}
	}
	if (set & CAPNG_SELECT_BOUNDS) {
		/*
		 * Without bounding set support, at run time or in the build
		 * headers, report the requested set as empty.
		 */
		if (!bounds_supported)
			empty = 1;
		else {
			if (m.bounds[0] == 0)
				empty = 1;
			else if (m.bounds[0] == 0xFFFFFFFFU)
				full = 1;
			else
				return CAPNG_PARTIAL;
			if ((m.bounds[1] & UPPER_MASK) == 0)
				empty = 1;
			else if ((m.bounds[1] & UPPER_MASK) == UPPER_MASK)
				full = 1;
			else
				return CAPNG_PARTIAL;
		}
	}
	if (set & CAPNG_SELECT_AMBIENT) {
		/*
		 * Likewise for ambient capabilities, which headers before
		 * Linux 4.3 do not define. Otherwise a query for only the
		 * ambient set would fall through as CAPNG_PARTIAL.
		 */
		if (!ambient_supported)
			empty = 1;
		else {
			if (m.ambient[0] == 0)
				empty = 1;
			else if (m.ambient[0] == 0xFFFFFFFFU)
				full = 1;
			else
				return CAPNG_PARTIAL;
			if ((m.ambient[1] & UPPER_MASK) == 0)
				empty = 1;
			else if ((m.ambient[1] & UPPER_MASK) == UPPER_MASK)
				full = 1;
			else
				return CAPNG_PARTIAL;
		}
	}
	if (empty == 1 && full == 0)
		return CAPNG_NONE;
	else if (empty == 0 && full == 1)
		return CAPNG_FULL;

	return CAPNG_PARTIAL;
}

// -1 - error, 0 - no caps, 1 partial caps, 2 full caps
capng_results_t capng_have_permitted_capabilities(void)
{
	int empty = 0;
	int lower_full = 0;

	// First, try to init with current set
	if (m.state < CAPNG_INIT) {
		if (capng_get_caps_process())
			return CAPNG_FAIL;
	}

	// If we still don't have anything, error out
	if (m.state < CAPNG_INIT)
		return CAPNG_FAIL;

	if (m.data.v3[0].permitted == 0)
		empty = 1;
	else if (m.data.v3[0].permitted == 0xFFFFFFFFU)
		lower_full = 1;
	else
		return CAPNG_PARTIAL;

	// At this point, lower 32 bits are either full or empty
	if ((m.data.v3[1].permitted & UPPER_MASK) == 0 && !lower_full)
		empty = 1;
	else if ((m.data.v3[1].permitted & UPPER_MASK) != UPPER_MASK || empty)
		return CAPNG_PARTIAL;

	// Partial is already handled, it's either empty or full now
	if (empty)
		return CAPNG_NONE;

	return CAPNG_FULL;
}

static int check_effective(unsigned int capability, unsigned int idx)
{
	return MASK(capability) & m.data.v3[idx].effective ? 1 : 0;
}

static int check_permitted(unsigned int capability, unsigned int idx)
{
	return MASK(capability) & m.data.v3[idx].permitted ? 1 : 0;
}

static int check_inheritable(unsigned int capability, unsigned int idx)
{
	return MASK(capability) & m.data.v3[idx].inheritable ? 1 : 0;
}

static int bounds_bit_check(unsigned int capability, unsigned int idx)
{
#ifdef PR_CAPBSET_DROP
	if (HAVE_PR_CAPBSET_DROP) {
		return MASK(capability) & m.bounds[idx] ? 1 : 0;
	}
#endif
	return 0;
}

static int ambient_bit_check(unsigned int capability, unsigned int idx)
{
#ifdef PR_CAP_AMBIENT
	if (HAVE_PR_CAP_AMBIENT) {
		return MASK(capability) & m.ambient[idx] ? 1 : 0;
	}
#endif
	return 0;
}

static int v1_check(unsigned int capability, __u32 data)
{
	return MASK(capability) & data ? 1 : 0;
}

int capng_have_capability(capng_type_t which, unsigned int capability)
{
	// First, try to init with current set
	if (m.state < CAPNG_INIT) {
		if (capng_get_caps_process())
			return 0;
	}

	// If we still don't have anything, error out
	if (m.state < CAPNG_INIT)
		return 0;
	if (m.cap_ver == 1 && capability > 31)
		return 0;
	if (!cap_valid(capability))
		return 0;

	if (m.cap_ver == 1) {
		if (which == CAPNG_EFFECTIVE)
			return v1_check(capability, m.data.v1.effective);
		else if (which == CAPNG_PERMITTED)
			return v1_check(capability, m.data.v1.permitted);
		else if (which == CAPNG_INHERITABLE)
			return v1_check(capability, m.data.v1.inheritable);
	} else {
		unsigned int idx;

		if (capability > 31) {
			idx = capability>>5;
			capability %= 32;
		} else
			idx = 0;

		if (which == CAPNG_EFFECTIVE)
			return check_effective(capability, idx);
		else if (which == CAPNG_PERMITTED)
			return check_permitted(capability, idx);
		else if (which == CAPNG_INHERITABLE)
			return check_inheritable(capability, idx);
		else if (which == CAPNG_BOUNDING_SET)
			return bounds_bit_check(capability, idx);
		else if (which == CAPNG_AMBIENT)
			return ambient_bit_check(capability, idx);
	}
	return 0;
}

/*
 * capng_last_cap - report the running kernel's highest capability number.
 *
 * The library detects this once at load time, so the value describes the
 * running kernel rather than the CAP_LAST_CAP of the build headers. It is
 * the bound every capability loop should use.
 */
unsigned int capng_last_cap(void)
{
	return last_cap;
}

char *capng_print_caps_numeric(capng_print_t where, capng_select_t set)
{
	char *ptr = NULL;

	if (m.state < CAPNG_INIT)
		return ptr;

	if (where == CAPNG_PRINT_STDOUT) {
		if (set & CAPNG_SELECT_CAPS) {
			if (m.cap_ver == 1) {
				printf( "Effective:    %08X\n"
					"Permitted:    %08X\n"
					"Inheritable:  %08X\n",
					m.data.v1.effective,
					m.data.v1.permitted,
					m.data.v1.inheritable);
			} else {
				printf( "Effective:    %08X, %08X\n"
					"Permitted:    %08X, %08X\n"
					"Inheritable:  %08X, %08X\n",
					m.data.v3[1].effective & UPPER_MASK,
					m.data.v3[0].effective,
					m.data.v3[1].permitted & UPPER_MASK,
					m.data.v3[0].permitted,
					m.data.v3[1].inheritable & UPPER_MASK,
					m.data.v3[0].inheritable);
			}
		}
#ifdef PR_CAPBSET_DROP
		if (HAVE_PR_CAPBSET_DROP) {
			if (set & CAPNG_SELECT_BOUNDS)
				printf("Bounding Set: %08X, %08X\n",
					m.bounds[1] & UPPER_MASK, m.bounds[0]);
		}
#endif
#ifdef PR_CAP_AMBIENT
		if (HAVE_PR_CAP_AMBIENT) {
			if (set & CAPNG_SELECT_AMBIENT)
				printf("Ambient:      %08X, %08X\n",
					m.ambient[1] & UPPER_MASK,
					m.ambient[0]);
		}
#endif
	} else if (where == CAPNG_PRINT_BUFFER) {
		if (set & CAPNG_SELECT_CAPS) {
			// Make it big enough for bounding & ambient set, too
			size_t buf_size = 180;
			ptr = malloc(buf_size);
			if (ptr == NULL)
				return ptr;
			if (m.cap_ver == 1) {
				// 22 * 3 + 1
				snprintf(ptr, buf_size,
					"Effective:   %08X\n"
					"Permitted:   %08X\n"
					"Inheritable: %08X\n",
					m.data.v1.effective,
					m.data.v1.permitted,
					m.data.v1.inheritable);
			} else {
				// 35 * 5 + 1  (bounding is 35)
				snprintf(ptr, buf_size,
					"Effective:   %08X, %08X\n"
					"Permitted:   %08X, %08X\n"
					"Inheritable: %08X, %08X\n",
					m.data.v3[1].effective & UPPER_MASK,
					m.data.v3[0].effective,
					m.data.v3[1].permitted & UPPER_MASK,
					m.data.v3[0].permitted,
					m.data.v3[1].inheritable & UPPER_MASK,
					m.data.v3[0].inheritable);
			}
		}
		if (set & CAPNG_SELECT_BOUNDS) {
#ifdef PR_CAPBSET_DROP
			if (HAVE_PR_CAPBSET_DROP) {
				char *s;
				// If ptr is NULL, we only room for bounding
				// and ambient
				if (ptr == NULL ) {
					ptr = malloc(80);
					if (ptr == NULL)
						return ptr;
					*ptr = 0;
					s = ptr;
				} else
					s = ptr + strlen(ptr);
				// prints 34 + 1 chars
				snprintf(s, 40, "Bounding Set: %08X, %08X\n",
						m.bounds[1] & UPPER_MASK,
						m.bounds[0]);
			}
#endif
		}
		if (set & CAPNG_SELECT_AMBIENT) {
#ifdef PR_CAP_AMBIENT
			if (HAVE_PR_CAP_AMBIENT) {
				char *s;
				// If ptr is NULL, we only have room for ambient
				if (ptr == NULL ) {
					ptr = malloc(40);
					if (ptr == NULL)
						return ptr;
					*ptr = 0;
					s = ptr;
				} else
					s = ptr + strlen(ptr);
				// prints 33 + 1 chars
				snprintf(s, 40, "Ambient Set: %08X, %08X\n",
						m.ambient[1] & UPPER_MASK,
						m.ambient[0]);
			}
#endif
		}
	}

	return ptr;
}

char *capng_print_caps_text(capng_print_t where, capng_type_t which)
{
	unsigned int i, cnt = 0;
	size_t total = 1;
	int found = 0;
	char *ptr = NULL;

	if (m.state < CAPNG_INIT)
		return ptr;

	if (where == CAPNG_PRINT_BUFFER) {
		for (i=0; i<=last_cap; i++) {
			if (capng_have_capability(which, i)) {
				const char *n = capng_capability_to_name(i);
				size_t len;

				if (n == NULL)
					n = "unknown";
				len = strlen(n);
				total += len;
				if (found)
					total += 2;
				found = 1;
			}
		}
		ptr = malloc(found ? total : sizeof("none"));
		if (ptr == NULL)
			return ptr;
		*ptr = 0;
		found = 0;
	}

	for (i=0; i<=last_cap; i++) {
		if (capng_have_capability(which, i)) {
			const char *n = capng_capability_to_name(i);
			size_t len;

			if (n == NULL)
				n = "unknown";
			len = strlen(n);
			if (where == CAPNG_PRINT_STDOUT) {
				if (found == 0)
					printf("%s", n);
				else
					printf(", %s", n);
			} else if (where == CAPNG_PRINT_BUFFER) {
				if (ptr == NULL)
					return NULL;
				if (found) {
					ptr[cnt++] = ',';
					ptr[cnt++] = ' ';
				}
				memcpy(ptr + cnt, n, len + 1);
				cnt += len;
			}
			found = 1;
		}
	}
	if (found == 0) {
		if (where == CAPNG_PRINT_STDOUT)
			printf("none");
		else if (where == CAPNG_PRINT_BUFFER && ptr)
			strcpy(ptr, "none");
		else
			return NULL;
	}
	return ptr;
}

void *capng_save_state(void)
{
	void *ptr = malloc(sizeof(m));
	if (ptr) {
		memcpy(ptr, &m, sizeof(m));
		if (copy_staged_additional_groups(ptr, &m)) {
			free(ptr);
			ptr = NULL;
		}
	}
	return ptr;
}

void capng_restore_state(void **state)
{
	if (state) {
		struct cap_ng *ptr = *state;
		if (ptr) {
			clear_staged_additional_groups(&m);
			memcpy(&m, ptr, sizeof(m));
			if (copy_staged_additional_groups(&m, ptr))
				m.state = CAPNG_ERROR;
			clear_staged_additional_groups(ptr);
		}
		free(ptr);
		*state = NULL;
	}
}
