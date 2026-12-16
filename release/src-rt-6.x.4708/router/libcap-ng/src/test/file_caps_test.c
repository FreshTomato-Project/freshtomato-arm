/* file_caps_test.c -- filesystem capability loading and writing tests
 * Copyright 2026 Red Hat Inc.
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
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1335, USA.
 */

#include "config.h"
/* Include the implementation to select the private legacy write state. */
#include "../cap-ng.c"
#include <byteswap.h>
#include <endian.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#ifdef HAVE_SYS_XATTR_H
# include <sys/xattr.h>
#elif defined(HAVE_ATTR_XATTR_H)
# include <attr/xattr.h>
#endif

#if defined(HAVE_SYS_XATTR_H) || defined(HAVE_ATTR_XATTR_H)

enum mock_revision {
	MOCK_REVISION_1,
	MOCK_REVISION_2,
#ifdef VFS_CAP_REVISION_3
	MOCK_REVISION_3,
#endif
};

static enum mock_revision mock_revision;
#ifdef VFS_CAP_REVISION_3
static struct vfs_ns_cap_data written_data;
#else
static struct vfs_cap_data written_data;
#endif
static size_t written_size;
static unsigned int write_count;
static unsigned int remove_count;
/* When set, fgetxattr returns these bytes instead of a valid revision. */
static const unsigned char *mock_raw;
static size_t mock_raw_size;

static __le32 cpu_to_le32(uint32_t value)
{
#if __BYTE_ORDER == __BIG_ENDIAN
	return bswap_32(value);
#else
	return value;
#endif
}

static uint32_t le32_to_cpu(__le32 value)
{
#if __BYTE_ORDER == __BIG_ENDIAN
	return bswap_32(value);
#else
	return value;
#endif
}

/*
 * Mock every xattr function referenced by cap-ng.o. Some static C libraries
 * put them in one archive member, so leaving one unresolved would pull in
 * definitions that conflict with the other mocks.
 *
 * Return only the selected ABI prefix. Poisoning the remainder makes any
 * access beyond the returned length deterministic, like a dirty stack slot.
 */
ssize_t fgetxattr(int fd, const char *name, void *value, size_t size)
{
#ifdef VFS_CAP_REVISION_3
	struct vfs_ns_cap_data data = { 0 };
#else
	struct vfs_cap_data data = { 0 };
#endif
	size_t xattr_size;

	(void)fd;
	if (strcmp(name, "security.capability") != 0) {
		errno = ENODATA;
		return -1;
	}
	if (mock_raw) {
		if (size < mock_raw_size) {
			errno = ERANGE;
			return -1;
		}
		memset(value, 0xFF, size);
		memcpy(value, mock_raw, mock_raw_size);
		return mock_raw_size;
	}

#ifdef VFS_CAP_REVISION_3
	if (mock_revision == MOCK_REVISION_3) {
		data.magic_etc = cpu_to_le32(VFS_CAP_REVISION_3 |
						VFS_CAP_FLAGS_EFFECTIVE);
		data.data[0].permitted = cpu_to_le32(1U << CAP_CHOWN);
		data.data[1].permitted = cpu_to_le32(1U);
		data.data[1].inheritable = cpu_to_le32(2U);
		data.rootid = cpu_to_le32(4242U);
		xattr_size = XATTR_CAPS_SZ_3;
	} else
#endif
	if (mock_revision == MOCK_REVISION_2) {
		data.magic_etc = cpu_to_le32(VFS_CAP_REVISION_2);
		data.data[0].permitted = cpu_to_le32(1U << CAP_CHOWN);
		data.data[0].inheritable = cpu_to_le32(1U << CAP_KILL);
		data.data[1].permitted = cpu_to_le32(4U);
		data.data[1].inheritable = cpu_to_le32(8U);
		xattr_size = XATTR_CAPS_SZ_2;
	} else {
		data.magic_etc = cpu_to_le32(VFS_CAP_REVISION_1 |
						VFS_CAP_FLAGS_EFFECTIVE);
		data.data[0].permitted = cpu_to_le32(1U << CAP_CHOWN);
		data.data[0].inheritable = cpu_to_le32(1U << CAP_KILL);
		xattr_size = XATTR_CAPS_SZ_1;
	}

	if (size < xattr_size) {
		errno = ERANGE;
		return -1;
	}
	memset(value, 0xFF, size);
	memcpy(value, &data, xattr_size);
	return xattr_size;
}

int fsetxattr(int fd, const char *name, const void *value, size_t size,
		int flags)
{
	(void)fd;
	(void)flags;
	if (strcmp(name, "security.capability") != 0 ||
						size > sizeof(written_data)) {
		errno = EINVAL;
		return -1;
	}

	memset(&written_data, 0, sizeof(written_data));
	memcpy(&written_data, value, size);
	written_size = size;
	write_count++;
	return 0;
}

int fremovexattr(int fd, const char *name)
{
	(void)fd;
	if (strcmp(name, "security.capability") != 0) {
		errno = EINVAL;
		return -1;
	}

	remove_count++;
	return 0;
}

static void check_numeric_caps(const char *expected)
{
	char *actual;

	actual = capng_print_caps_numeric(CAPNG_PRINT_BUFFER,
					CAPNG_SELECT_CAPS);
	if (actual == NULL || strcmp(actual, expected) != 0) {
		fprintf(stderr, "Unexpected capability state:\n%s",
			actual == NULL ? "(null)\n" : actual);
		free(actual);
		abort();
	}
	free(actual);
}

static void check_write(int fd, uint32_t magic, size_t expected_size)
{
	written_size = 0;
	write_count = 0;
	remove_count = 0;
	if (capng_apply_caps_fd(fd) != 0 || write_count != 1 || remove_count ||
	    written_size != expected_size ||
	    le32_to_cpu(written_data.magic_etc) != magic) {
		fprintf(stderr, "Expected one capability write, magic 0x%08x\n",
			magic);
		abort();
	}
}

static void check_written_word(unsigned int word, uint32_t permitted,
			       uint32_t inheritable)
{
	if (le32_to_cpu(written_data.data[word].permitted) != permitted ||
	    le32_to_cpu(written_data.data[word].inheritable) != inheritable)
		abort();
}

static void check_written_caps(int fd, uid_t rootid, uint32_t revision,
			       size_t expected_size)
{
	capng_clear(CAPNG_SELECT_CAPS);
	if (capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_PERMITTED,
							CAP_CHOWN) != 0)
		abort();
#ifdef VFS_CAP_REVISION_3
	if (capng_set_rootid(rootid) != 0)
		abort();
#else
	/*
	 * Without V3 support in the build headers, capng_set_rootid is
	 * documented to fail, and every write uses the V2 format.
	 */
	if (rootid != CAPNG_UNSET_ROOTID || capng_set_rootid(rootid) != -1)
		abort();
#endif
	if (capng_get_rootid() != rootid)
		abort();

	check_write(fd, revision | VFS_CAP_FLAGS_EFFECTIVE, expected_size);
	check_written_word(0, 1U << CAP_CHOWN, 0);
	check_written_word(1, 0, 0);
#ifdef VFS_CAP_REVISION_3
	if (revision == VFS_CAP_REVISION_3 &&
			le32_to_cpu(written_data.rootid) != (uint32_t)rootid)
		abort();
#endif
}

static void check_single_v2_cap(int fd, capng_type_t type, unsigned int cap)
{
	unsigned int word = cap / 32;
	uint32_t mask = 1U << (cap % 32);

	capng_clear(CAPNG_SELECT_CAPS);
	if (capng_update(CAPNG_ADD, type, cap) != 0) {
		/* Older kernels may lack capabilities in the upper word. */
		if (word && errno == EINVAL)
			return;
		abort();
	}
	check_write(fd, VFS_CAP_REVISION_2, XATTR_CAPS_SZ_2);
	check_written_word(word, type == CAPNG_PERMITTED ? mask : 0,
			   type == CAPNG_INHERITABLE ? mask : 0);
	check_written_word(1 - word, 0, 0);
}

static void test_revision_1_writes(int fd)
{
	mock_revision = MOCK_REVISION_1;
	if (capng_get_caps_fd(fd) != 0)
		abort();
	check_write(fd, VFS_CAP_REVISION_2 | VFS_CAP_FLAGS_EFFECTIVE,
		    XATTR_CAPS_SZ_2);
	check_written_word(0, 1U << CAP_CHOWN, 1U << CAP_KILL);
	check_written_word(1, 0, 0);

	/* The first write after a V1 load must also handle upper-only masks. */
	if (capng_get_caps_fd(fd) != 0)
		abort();
	check_single_v2_cap(fd, CAPNG_PERMITTED, 32);
	if (capng_get_caps_fd(fd) != 0)
		abort();
	check_single_v2_cap(fd, CAPNG_INHERITABLE, 32);
}

static void test_revision_1_effective_flag(int fd)
{
	const unsigned char effective_data[12] = {
		0x01, 0x00, 0x00, 0x01,
		0x01, 0x00, 0x00, 0x00,
		0x20, 0x00, 0x00, 0x00,
	};
	const unsigned char permitted_data[12] = {
		0x00, 0x00, 0x00, 0x01,
		0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00,
	};

	capng_clear(CAPNG_SELECT_CAPS);
	/* V1 reads select V2 writes on modern builds, so force this branch. */
	m.vfs_cap_ver = 1;
	if (capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_PERMITTED,
			 CAP_CHOWN) != 0 ||
	    capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_INHERITABLE,
			 CAP_KILL) != 0)
		abort();
	check_write(fd, VFS_CAP_REVISION_1 | VFS_CAP_FLAGS_EFFECTIVE,
		    sizeof(effective_data));
	if (memcmp(&written_data, effective_data, sizeof(effective_data)))
		abort();

	capng_clear(CAPNG_SELECT_CAPS);
	if (capng_update(CAPNG_ADD, CAPNG_PERMITTED, CAP_CHOWN) != 0)
		abort();
	check_write(fd, VFS_CAP_REVISION_1, sizeof(permitted_data));
	if (memcmp(&written_data, permitted_data, sizeof(permitted_data)))
		abort();
}

/* Load a valid xattr that sets a rootid where the build supports one. */
static void load_baseline(void)
{
#ifdef VFS_CAP_REVISION_3
	mock_revision = MOCK_REVISION_3;
#else
	mock_revision = MOCK_REVISION_2;
#endif
	mock_raw = NULL;
	if (capng_get_caps_fd(-1) != 0)
		abort();
}

static void put_le32(unsigned char *p, uint32_t value)
{
	p[0] = value & 0xff;
	p[1] = (value >> 8) & 0xff;
	p[2] = (value >> 16) & 0xff;
	p[3] = (value >> 24) & 0xff;
}

/*
 * A malformed xattr must fail with EINVAL and leave the stored state as it
 * was, like a file without capabilities. It must not poison the thread:
 * filecap clears, loads, and queries each file in turn, so a sticky error
 * would hide every capability after the first malformed file.
 */
static void test_malformed_xattrs(void)
{
	static const struct {
		uint32_t magic;
		size_t size;
		const char *what;
	} cases[] = {
		{ VFS_CAP_REVISION_1, XATTR_CAPS_SZ_2, "revision 1, V2 size" },
		{ VFS_CAP_REVISION_2, XATTR_CAPS_SZ_1, "revision 2, V1 size" },
#ifdef VFS_CAP_REVISION_3
		{ VFS_CAP_REVISION_2, XATTR_CAPS_SZ_3, "revision 2, V3 size" },
		{ VFS_CAP_REVISION_3, XATTR_CAPS_SZ_2, "revision 3, V2 size" },
#endif
		{ 0x04000000U, XATTR_CAPS_SZ_2, "unknown revision" },
		{ 0, 0, "empty value" },
	};
	unsigned char raw[32];
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char *before, *after;
		uid_t rootid;
		int ver, rc;

		/* The permitted bits differ from the baseline's. */
		memset(raw, 0, sizeof(raw));
		put_le32(raw, cases[i].magic | VFS_CAP_FLAGS_EFFECTIVE);
		put_le32(raw + 4, 1U << CAP_SYS_ADMIN);
		put_le32(raw + 12, 1U << (CAP_SYSLOG % 32));

		load_baseline();
		before = capng_print_caps_numeric(CAPNG_PRINT_BUFFER,
						  CAPNG_SELECT_CAPS);
		rootid = capng_get_rootid();
		ver = m.vfs_cap_ver;
		if (before == NULL)
			abort();

		mock_raw = raw;
		mock_raw_size = cases[i].size;
		errno = 0;
		rc = capng_get_caps_fd(-1);
		if (rc != -1 || errno != EINVAL) {
			fprintf(stderr, "%s: rc %d errno %d, expected EINVAL\n",
				cases[i].what, rc, errno);
			abort();
		}
		after = capng_print_caps_numeric(CAPNG_PRINT_BUFFER,
						 CAPNG_SELECT_CAPS);
		/* A changed write version would drop the rootid on rewrite. */
		if (after == NULL || strcmp(before, after) ||
		    capng_get_rootid() != rootid || m.vfs_cap_ver != ver ||
		    m.state < CAPNG_INIT) {
			fprintf(stderr, "%s changed the stored state\n",
				cases[i].what);
			abort();
		}
		free(before);
		free(after);

		/*
		 * Repeat filecap's per-file sequence. With a cleared state the
		 * file has no capabilities; the query must not fall back to
		 * reading this process.
		 */
		capng_clear(CAPNG_SELECT_BOTH);
		if (capng_get_caps_fd(-1) != -1 || errno != EINVAL ||
		    m.state < CAPNG_INIT ||
		    capng_have_capabilities(CAPNG_SELECT_CAPS) != CAPNG_NONE ||
		    capng_have_permitted_capabilities() != CAPNG_NONE) {
			fprintf(stderr, "%s: cleared state not kept\n",
				cases[i].what);
			abort();
		}

		/* The next well-formed file still loads. */
		mock_raw = NULL;
		mock_revision = MOCK_REVISION_2;
		capng_clear(CAPNG_SELECT_BOTH);
		if (capng_get_caps_fd(-1) != 0) {
			fprintf(stderr, "%s poisoned later loads\n",
				cases[i].what);
			abort();
		}
		check_numeric_caps("Effective:   00000000, 00000000\n"
				   "Permitted:   00000004, 00000001\n"
				   "Inheritable: 00000008, 00000020\n");
	}
	mock_raw = NULL;
}

int main(void)
{
	FILE *file;
	int fd;

	test_malformed_xattrs();

#ifdef VFS_CAP_REVISION_3
	mock_revision = MOCK_REVISION_3;
	if (capng_get_caps_fd(-1) != 0) {
		puts("Failed loading revision 3 file capabilities");
		abort();
	}
	check_numeric_caps("Effective:   00000003, 00000001\n"
			   "Permitted:   00000001, 00000001\n"
			   "Inheritable: 00000002, 00000000\n");
	if (capng_get_rootid() != 4242) {
		puts("Failed loading revision 3 rootid");
		abort();
	}
#endif

	mock_revision = MOCK_REVISION_1;
	if (capng_get_caps_fd(-1) != 0) {
		puts("Failed loading revision 1 file capabilities");
		abort();
	}
	check_numeric_caps("Effective:   00000000, 00000021\n"
			   "Permitted:   00000000, 00000001\n"
			   "Inheritable: 00000000, 00000020\n");
	if (capng_get_rootid() != CAPNG_UNSET_ROOTID) {
		puts("Revision 1 load retained a rootid");
		abort();
	}

	mock_revision = MOCK_REVISION_2;
	if (capng_get_caps_fd(-1) != 0) {
		puts("Failed loading revision 2 file capabilities");
		abort();
	}
	check_numeric_caps("Effective:   00000000, 00000000\n"
			   "Permitted:   00000004, 00000001\n"
			   "Inheritable: 00000008, 00000020\n");
	if (capng_get_rootid() != CAPNG_UNSET_ROOTID) {
		puts("Revision 2 load retained a rootid");
		abort();
	}

	file = tmpfile();
	if (file == NULL)
		abort();
	fd = fileno(file);
	check_single_v2_cap(fd, CAPNG_PERMITTED, CAP_CHOWN);
	check_single_v2_cap(fd, CAPNG_INHERITABLE, CAP_KILL);
	capng_clear(CAPNG_SELECT_CAPS);
	write_count = 0;
	remove_count = 0;
	if (capng_apply_caps_fd(fd) != 0 || write_count || remove_count != 1) {
		fputs("Expected one capability removal for empty masks\n", stderr);
		abort();
	}
	test_revision_1_writes(fd);
	check_written_caps(fd, CAPNG_UNSET_ROOTID, VFS_CAP_REVISION_2,
			 XATTR_CAPS_SZ_2);
#ifdef VFS_CAP_REVISION_3
	check_written_caps(fd, 0, VFS_CAP_REVISION_3, XATTR_CAPS_SZ_3);
	check_written_caps(fd, 4242, VFS_CAP_REVISION_3, XATTR_CAPS_SZ_3);
	check_written_caps(fd, (uid_t)UINT32_C(0x80000000),
			 VFS_CAP_REVISION_3, XATTR_CAPS_SZ_3);
	check_written_caps(fd, CAPNG_UNSET_ROOTID, VFS_CAP_REVISION_2,
			 XATTR_CAPS_SZ_2);
#endif
	test_revision_1_effective_flag(fd);
	fclose(file);

	return EXIT_SUCCESS;
}
#else
int main(void)
{
	return 77;
}
#endif
