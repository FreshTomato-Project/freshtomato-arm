// SPDX-License-Identifier: GPL-2.0-or-later
/* Kernel integration fixtures. Each invocation runs in a disposable process;
 * no mocks replace libcap-ng, procfs, or capability syscalls.
 */
#include "config.h"
#include "cap-ng.h"
#include <endian.h>
#include <errno.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <linux/securebits.h>
#include <pthread.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <grp.h>
#include <unistd.h>

struct masks { uint64_t e, p, i; };

static void fail(const char *operation)
{
	fprintf(stderr, "FAIL: %s: errno=%d (%s)\n", operation, errno,
		strerror(errno));
	exit(1);
}

static void unavailable(const char *operation)
{
	fprintf(stderr, "UNAVAILABLE: %s: errno=%d (%s)\n", operation,
		errno, strerror(errno));
	exit(77);
}

static void require(int condition, const char *message)
{
	if (!condition) {
		fprintf(stderr, "FAIL: %s\n", message);
		exit(1);
	}
}

static struct masks kernel_masks(void)
{
	struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct d[2] = { 0 };

	if (syscall(SYS_capget, &h, d))
		fail("capget");
	return (struct masks) {
		d[0].effective | ((uint64_t)d[1].effective << 32),
		d[0].permitted | ((uint64_t)d[1].permitted << 32),
		d[0].inheritable | ((uint64_t)d[1].inheritable << 32)
	};
}

static void compare_snapshot(void)
{
	struct masks m = kernel_masks();
	unsigned int bit;

	if (capng_get_caps_process())
		fail("capng_get_caps_process");
	for (bit = 0; bit < 64; bit++) {
		int bound = prctl(PR_CAPBSET_READ, bit, 0, 0, 0);
#ifdef PR_CAP_AMBIENT
		int ambient;
#endif

		if (bound < 0 && errno != EINVAL)
			fail("PR_CAPBSET_READ");
		require(capng_have_capability(CAPNG_EFFECTIVE, bit) ==
			!!(m.e & (1ULL << bit)), "effective set differs from capget");
		require(capng_have_capability(CAPNG_PERMITTED, bit) ==
			!!(m.p & (1ULL << bit)), "permitted set differs from capget");
		require(capng_have_capability(CAPNG_INHERITABLE, bit) ==
			!!(m.i & (1ULL << bit)), "inheritable set differs from capget");
		/* Include metadata sets: the no-procfs fallback must recover
		 * these from prctl, not silently replace them with empty sets.
		 */
		require(capng_have_capability(CAPNG_BOUNDING_SET, bit) ==
			(bound == 1), "bounding set differs from prctl");
#ifdef PR_CAP_AMBIENT
		ambient = prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, bit, 0, 0);

		if (ambient < 0 && errno != EINVAL)
			fail("PR_CAP_AMBIENT_IS_SET");
		require(capng_have_capability(CAPNG_AMBIENT, bit) ==
			(ambient == 1), "ambient set differs from prctl");
#endif
	}
}

static int available_bit(void)
{
	struct masks m = kernel_masks();
	unsigned int bit;

	for (bit = 0; bit < 64; bit++)
		if ((m.p & (1ULL << bit)) &&
		    prctl(PR_CAPBSET_READ, bit, 0, 0, 0) == 1)
			return bit;
	errno = EPERM;
	unavailable("no capability in both permitted and bounding sets");
	return -1;
}

/* A permitted capability that capng_change_id does not borrow itself. */
static int retained_bit(void)
{
	struct masks m = kernel_masks();
	unsigned int bit;

	for (bit = 0; bit < 64; bit++)
		if ((m.p & (1ULL << bit)) && bit != CAP_SETPCAP &&
		    bit != CAP_SETUID && bit != CAP_SETGID)
			return bit;
	errno = EPERM;
	unavailable("no permitted capability to retain across the transition");
	return -1;
}

static void require_transition_caps(void)
{
	uint64_t need = (1ULL << CAP_SETUID) | (1ULL << CAP_SETGID) |
			(1ULL << CAP_SETPCAP);

	if ((kernel_masks().e & need) != need) {
		errno = EPERM;
		unavailable("transition needs effective SETUID, SETGID and SETPCAP");
	}
}

/* Read NoNewPrivs from /proc/self/status, independently of prctl. */
static int status_no_new_privs(void)
{
	FILE *status = fopen("/proc/self/status", "r");
	char line[256];
	int value = -1;

	if (!status)
		fail("open /proc/self/status");
	while (fgets(line, sizeof(line), status))
		if (sscanf(line, "NoNewPrivs: %d", &value) == 1)
			break;
	fclose(status);
	return value;
}

/*
 * change_id - a real privilege drop, checked against independent reads.
 *
 * Drops to 65534 with one retained capability, no supplementary groups,
 * an empty bounding and ambient set, and no_new_privs set last.
 */
static void change_id(void)
{
	int bit = retained_bit(), rc;
	uid_t ruid, euid, suid;
	gid_t rgid, egid, sgid;
	struct masks m;
	unsigned int i;

	require_transition_caps();
	if (capng_get_caps_process())
		fail("capng_get_caps_process");
	capng_clear(CAPNG_SELECT_CAPS);
	if (capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_PERMITTED, bit))
		fail("stage retained capability");
	rc = capng_change_id(65534, 65534, CAPNG_DROP_SUPP_GRP |
			     CAPNG_CLEAR_BOUNDING | CAPNG_CLEAR_AMBIENT |
			     CAPNG_SET_NO_NEW_PRIVS);
	if (rc) {
		fprintf(stderr, "FAIL: capng_change_id returned %d\n", rc);
		exit(1);
	}
	if (getresuid(&ruid, &euid, &suid) || getresgid(&rgid, &egid, &sgid))
		fail("getresuid/getresgid");
	require(ruid == 65534 && euid == 65534 && suid == 65534 &&
		rgid == 65534 && egid == 65534 && sgid == 65534,
		"user or group IDs were not all changed");
	require(getgroups(0, NULL) == 0, "supplementary groups were not dropped");
	m = kernel_masks();
	require(m.e == 1ULL << bit && m.p == 1ULL << bit && m.i == 0,
		"capability sets differ from the request");
	for (i = 0; i < 64; i++) {
		require(prctl(PR_CAPBSET_READ, i, 0, 0, 0) <= 0,
			"bounding set was not cleared");
#ifdef PR_CAP_AMBIENT
		require(prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, i, 0, 0) <= 0,
			"ambient set was not cleared");
#endif
	}
	require(prctl(PR_GET_KEEPCAPS, 0, 0, 0, 0) == 0, "keepcaps left enabled");
	require(prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1 &&
		status_no_new_privs() == 1, "no_new_privs was not set");
	compare_snapshot();
	puts("PASS: capng_change_id drop agrees with independent kernel reads");
}

/*
 * change_id_failure - a real failed transition leaves nothing staged.
 *
 * An account lookup for a UID without a passwd entry fails after the kernel
 * already holds the temporary SETUID/SETGID working set. A caller that then
 * applies its staged state must get only the capability it requested.
 */
static void change_id_failure(void)
{
	int bit = retained_bit(), rc;
	uid_t missing = 2147480000;
	struct masks m;

	require_transition_caps();
	while (getpwuid(missing) && missing > 2147400000)
		missing--;
	if (getpwuid(missing)) {
		errno = EEXIST;
		unavailable("no unused UID for the lookup failure");
	}
	if (capng_get_caps_process())
		fail("capng_get_caps_process");
	capng_clear(CAPNG_SELECT_CAPS);
	if (capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_PERMITTED, bit))
		fail("stage retained capability");
	rc = capng_change_id(missing, -1, CAPNG_INIT_SUPP_GRP);
	if (rc != -10) {
		fprintf(stderr, "FAIL: expected -10 from the lookup, got %d\n", rc);
		exit(1);
	}
	require(!capng_have_capability(CAPNG_EFFECTIVE, CAP_SETUID) &&
		!capng_have_capability(CAPNG_PERMITTED, CAP_SETUID) &&
		!capng_have_capability(CAPNG_EFFECTIVE, CAP_SETGID) &&
		!capng_have_capability(CAPNG_PERMITTED, CAP_SETGID),
		"failed transition left temporary capabilities staged");
	require(capng_have_capability(CAPNG_EFFECTIVE, bit),
		"failed transition lost the requested capability");
	if (capng_apply(CAPNG_SELECT_CAPS))
		fail("apply after failed transition");
	m = kernel_masks();
	require(m.e == 1ULL << bit && m.p == 1ULL << bit,
		"apply after failure installed capabilities that were not requested");
	puts("PASS: failed capng_change_id leaves only the requested capability");
}

/* The lowest permitted capability in the upper word, also never borrowed. */
static int retained_high_bit(void)
{
	struct masks m = kernel_masks();
	unsigned int bit;

	for (bit = 32; bit < 64; bit++)
		if (m.p & (1ULL << bit))
			return bit;
	errno = EPERM;
	unavailable("no permitted capability above 31 to retain");
	return -1;
}

static int get_groups(gid_t **list)
{
	int n = getgroups(0, NULL);

	if (n < 0)
		fail("getgroups");
	*list = calloc(n ? n : 1, sizeof(gid_t));
	if (!*list || getgroups(n, *list) != n)
		fail("getgroups");
	return n;
}

#ifdef SECCOMP_MODE_FILTER
/* seccomp_data holds 64-bit arguments; compare the low word. */
#if __BYTE_ORDER == __LITTLE_ENDIAN
#define ARG_LOW(n) (offsetof(struct seccomp_data, args[n]))
#else
#define ARG_LOW(n) (offsetof(struct seccomp_data, args[n]) + 4)
#endif

/*
 * One step of capng_change_id to fail. On 32-bit ABIs glibc may use the
 * *32 variants of the ID syscalls, so up to two numbers are matched.
 */
struct injection {
	const char *name;
	long nr[2];
	unsigned int nargs;		/* leading arguments to match, 0-2 */
	unsigned int arg[2];
	int staged_groups;		/* use CAPNG_APPLY_STAGED_GROUPS */
	int expected;			/* capng_change_id return code */
	int gid_changed, uid_changed;
	int keepcaps_after;
	int capset_blocked;
};

#ifdef __NR_setresuid32
#define NR_SETRESUID { __NR_setresuid, __NR_setresuid32 }
#define NR_SETRESGID { __NR_setresgid, __NR_setresgid32 }
#define NR_SETGROUPS { __NR_setgroups, __NR_setgroups32 }
#else
#define NR_SETRESUID { __NR_setresuid, __NR_setresuid }
#define NR_SETRESGID { __NR_setresgid, __NR_setresgid }
#define NR_SETGROUPS { __NR_setgroups, __NR_setgroups }
#endif

static const struct injection injections[] = {
	{ "keepcaps-on", { __NR_prctl, __NR_prctl }, 2,
	  { PR_SET_KEEPCAPS, 1 }, 0, -2, 0, 0, 0, 0 },
	{ "capset", { __NR_capset, __NR_capset }, 0, { 0, 0 },
	  0, -3, 0, 0, 0, 1 },
	{ "setresgid", NR_SETRESGID, 0, { 0, 0 }, 0, -4, 0, 0, 0, 0 },
	{ "setgroups-drop", NR_SETGROUPS, 0, { 0, 0 }, 0, -11, 1, 0, 0, 0 },
	{ "setgroups-staged", NR_SETGROUPS, 0, { 0, 0 }, 1, -14, 1, 0, 0, 0 },
	{ "setresuid", NR_SETRESUID, 0, { 0, 0 }, 0, -6, 1, 0, 0, 0 },
	{ "keepcaps-off", { __NR_prctl, __NR_prctl }, 2,
	  { PR_SET_KEEPCAPS, 0 }, 0, -7, 1, 1, 1, 0 },
	{ "no-new-privs", { __NR_prctl, __NR_prctl }, 1,
	  { PR_SET_NO_NEW_PRIVS, 0 }, 0, -18, 1, 1, 0, 0 },
};

/*
 * Make the selected syscall fail with EPERM in this process only. The
 * filter is inherited by nothing that outlives the disposable child.
 */
static void inject_failure(const struct injection *in)
{
	struct sock_filter f[12];
	unsigned int n = 0, i;
	const unsigned int allow = 3 + 2 * in->nargs + 1;
	struct sock_fprog prog;

	/*
	 * A jump's offset counts from the next instruction. Compute each one
	 * from the instruction's own index before storing it: reading n in
	 * the same expression as n++ is unsequenced.
	 */
	f[n] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
				offsetof(struct seccomp_data, nr));
	n++;
	f[n] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
				in->nr[0], 1, 0);
	n++;
	f[n] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
				in->nr[1], 0, allow - n - 1);
	n++;
	for (i = 0; i < in->nargs; i++) {
		f[n] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
					ARG_LOW(i));
		n++;
		f[n] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
					in->arg[i], 0, allow - n - 1);
		n++;
	}
	f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K,
				SECCOMP_RET_ERRNO | EPERM);
	f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K,
				SECCOMP_RET_ALLOW);
	require(n == allow + 1, "seccomp program layout");
	prog.len = n;
	prog.filter = f;
	if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog, 0, 0))
		unavailable("install seccomp failure injection");
}

static int ids_are(uid_t u0, uid_t u1, uid_t u2, uid_t want_u,
		   gid_t g0, gid_t g1, gid_t g2, gid_t want_g)
{
	return u0 == want_u && u1 == want_u && u2 == want_u &&
	       g0 == want_g && g1 == want_g && g2 == want_g;
}

/*
 * One injected failure, in a disposable child. The kernel credentials are
 * not rolled back (callers are told to exit), but the call must report the
 * failing step, never leave no_new_privs set after a failure, and leave
 * libcap-ng staging only what the caller requested.
 */
static void injected_case(const struct injection *in, int low, int high)
{
	uint64_t want = (1ULL << low) | (1ULL << high);
	uid_t ru, eu, su, ru0, eu0, su0;
	gid_t rg, eg, sg, rg0, eg0, sg0, nobody = 65534;
	gid_t *groups0, *groups;
	int ngroups0, ngroups, rc, flags;
	struct masks before = kernel_masks(), m;
	unsigned int i;

	if (getresuid(&ru0, &eu0, &su0) || getresgid(&rg0, &eg0, &sg0))
		fail("getresuid/getresgid");
	ngroups0 = get_groups(&groups0);
	if (capng_get_caps_process())
		fail("capng_get_caps_process");
	capng_clear(CAPNG_SELECT_CAPS);
	if (capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_PERMITTED, low) ||
	    capng_update(CAPNG_ADD, CAPNG_EFFECTIVE | CAPNG_PERMITTED, high))
		fail("stage retained capabilities");
	flags = CAPNG_CLEAR_BOUNDING | CAPNG_CLEAR_AMBIENT |
		CAPNG_SET_NO_NEW_PRIVS;
	if (in->staged_groups) {
		if (capng_stage_additional_groups(&nobody, 1))
			fail("stage additional groups");
		flags |= CAPNG_APPLY_STAGED_GROUPS;
	} else
		flags |= CAPNG_DROP_SUPP_GRP;

	inject_failure(in);
	rc = capng_change_id(65534, 65534, flags);
	if (rc != in->expected) {
		fprintf(stderr, "FAIL: %s: expected %d, got %d\n", in->name,
			in->expected, rc);
		exit(1);
	}

	/* The kernel holds exactly the steps before the failing one. */
	if (getresuid(&ru, &eu, &su) || getresgid(&rg, &eg, &sg))
		fail("getresuid/getresgid");
	require(ids_are(ru, eu, su, in->uid_changed ? 65534 : ru0,
			rg, eg, sg, in->gid_changed ? 65534 : rg0) &&
		(in->uid_changed || (eu == eu0 && su == su0)) &&
		(in->gid_changed || (eg == eg0 && sg == sg0)),
		"IDs differ from the steps that preceded the failure");
	if (in->expected == -11 || in->expected == -14) {
		ngroups = get_groups(&groups);
		require(ngroups == ngroups0 &&
			!memcmp(groups, groups0, ngroups * sizeof(gid_t)),
			"blocked setgroups changed the groups");
		free(groups);
	}
	free(groups0);
	require(prctl(PR_GET_KEEPCAPS, 0, 0, 0, 0) == in->keepcaps_after,
		"keepcaps differs after the failure");
	require(prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 0 &&
		status_no_new_privs() == 0,
		"no_new_privs was set although the transition failed");

	/* Only the requested capabilities remain staged. */
	require(!capng_have_capability(CAPNG_EFFECTIVE, CAP_SETUID) &&
		!capng_have_capability(CAPNG_PERMITTED, CAP_SETUID) &&
		!capng_have_capability(CAPNG_EFFECTIVE, CAP_SETGID) &&
		!capng_have_capability(CAPNG_PERMITTED, CAP_SETGID) &&
		!capng_have_capability(CAPNG_EFFECTIVE, CAP_SETPCAP) &&
		!capng_have_capability(CAPNG_PERMITTED, CAP_SETPCAP),
		"failed transition left temporary capabilities staged");
	require(capng_have_capability(CAPNG_PERMITTED, low) &&
		capng_have_capability(CAPNG_PERMITTED, high),
		"failed transition lost a requested capability");
	if (in->capset_blocked) {
		m = kernel_masks();
		require(m.e == before.e && m.p == before.p && m.i == before.i,
			"blocked capset changed the capability sets");
	} else {
		/* -18 already installed them; reapplying is idempotent. */
		if (capng_apply(CAPNG_SELECT_CAPS))
			fail("apply after failed transition");
		m = kernel_masks();
		require(m.e == want && m.p == want && m.i == 0,
			"apply after failure installed capabilities that were "
			"not requested");
	}
	if (in->expected == -18) {
		/* Every other change was made, as documented for -18. */
		for (i = 0; i < 64; i++)
			require(prctl(PR_CAPBSET_READ, i, 0, 0, 0) <= 0,
				"bounding set was not cleared before -18");
	}
	printf("PASS: %s fails with %d and stages only the request\n",
	       in->name, rc);
}
#endif

/*
 * change_id_injected - fail each capng_change_id step for real.
 *
 * Each case runs in its own child, which installs a seccomp filter so one
 * syscall fails with EPERM, then requests a full drop with no_new_privs.
 * The children change only their own credentials and exit.
 */
static void change_id_injected(void)
{
#ifdef SECCOMP_MODE_FILTER
	int low = retained_bit(), high = retained_high_bit();
	unsigned int i;
	int unavailable_seen = 0;

	require_transition_caps();
	if (prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 0) {
		errno = EPERM;
		unavailable("no_new_privs already set; cannot observe -18");
	}
	for (i = 0; i < sizeof(injections) / sizeof(injections[0]); i++) {
		int status;
		pid_t child;

		fflush(NULL);
		child = fork();
		if (child < 0)
			fail("fork");
		if (!child) {
			injected_case(&injections[i], low, high);
			fflush(NULL);
			_exit(0);
		}
		if (waitpid(child, &status, 0) != child)
			fail("waitpid");
		if (WIFEXITED(status) && WEXITSTATUS(status) == 77)
			unavailable_seen = 1;
		else if (!WIFEXITED(status) || WEXITSTATUS(status)) {
			fprintf(stderr, "FAIL: injected case %s: %s %d\n",
				injections[i].name,
				WIFSIGNALED(status) ? "signal" : "exit",
				WIFSIGNALED(status) ? WTERMSIG(status) :
				WEXITSTATUS(status));
			exit(1);
		}
	}
	if (unavailable_seen)
		exit(77);
	puts("PASS: every injected capng_change_id failure was contained");
#else
	errno = ENOSYS;
	unavailable("seccomp filters absent from build headers");
#endif
}

static void mount_namespace(void)
{
	if (unshare(CLONE_NEWNS))
		unavailable("unshare(CLONE_NEWNS)");
	/* Propagation must be private before covering /proc. */
	if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL))
		unavailable("make mount propagation private");
}

static void procfs_recovery(void)
{
	pid_t child;
	int gate[2], status, rc, error;
	char byte;

	mount_namespace();
	if (mount("tmpfs", "/proc", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC,
		  "size=64k"))
		unavailable("mount private tmpfs over /proc");
	if (pipe(gate))
		fail("pipe");
	child = fork();
	if (child < 0)
		fail("fork");
	if (!child) {
		close(gate[1]);
		/* EOF also releases the child if the parent fails or is killed. */
		(void)read(gate[0], &byte, 1);
		_exit(0);
	}
	close(gate[0]);
	capng_setpid(0);
	compare_snapshot();
	capng_setpid(child);
	errno = 0;
	rc = capng_get_caps_process();
	error = errno;
	close(gate[1]);
	if (waitpid(child, &status, 0) != child)
		fail("waitpid");
	require(rc == -1 && error == ENOENT,
		"remote read without procfs did not fail with ENOENT");
	capng_clear(CAPNG_SELECT_ALL);
	capng_setpid(0);
	compare_snapshot();
	puts("PASS: real remote metadata failure followed by self fallback");
}

static void exited_target(void)
{
	pid_t child = fork();
	int status, rc, error;

	if (child < 0)
		fail("fork");
	if (!child)
		_exit(0);
	if (waitpid(child, &status, 0) != child)
		fail("waitpid");
	capng_setpid(child);
	errno = 0;
	rc = capng_get_caps_process();
	error = errno;
	require(rc == -1 && error == ESRCH, "reaped target did not give ESRCH");
	capng_clear(CAPNG_SELECT_ALL);
	capng_setpid(0);
	compare_snapshot();
	puts("PASS: real target exit did not poison subsequent reads");
}

static void *thread_caps(void *unused)
{
	struct masks leader = kernel_masks();
	struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct d[2] = { 0 };
	(void)unused;

	/* Raw capset changes just this worker. Keep the leader's sets intact. */
	if (syscall(SYS_capset, &h, d))
		fail("worker capset");
	capng_setpid(0);
	compare_snapshot();
	capng_setpid(getpid());
	if (capng_get_caps_process())
		fail("read leader from worker");
	for (unsigned int bit = 0; bit < 64; bit++)
		require(capng_have_capability(CAPNG_PERMITTED, bit) ==
			!!(leader.p & (1ULL << bit)), "leader confused with worker");
	return NULL;
}

static void threads(void)
{
	pthread_t worker;
	struct masks before = kernel_masks(), after;
	int rc;

	if (!before.p) {
		errno = EPERM;
		unavailable("thread test needs nonempty leader capabilities");
	}
	rc = pthread_create(&worker, NULL, thread_caps, NULL);
	if (rc) {
		errno = rc;
		fail("pthread_create");
	}
	rc = pthread_join(worker, NULL);
	if (rc) {
		errno = rc;
		fail("pthread_join");
	}
	after = kernel_masks();
	require(before.e == after.e && before.p == after.p && before.i == after.i,
		"worker changed leader credentials");
	puts("PASS: kernel thread credentials and remote leader reads agree");
}

static void bounding(void)
{
	int bit = available_bit();

	if (!(kernel_masks().e & (1ULL << CAP_SETPCAP))) {
		errno = EPERM;
		unavailable("bounding drop requires effective CAP_SETPCAP");
	}
	if (capng_get_caps_process() ||
	    capng_update(CAPNG_DROP, CAPNG_BOUNDING_SET, bit) ||
	    capng_apply(CAPNG_SELECT_BOUNDS))
		fail("libcap-ng bounding drop");
	require(prctl(PR_CAPBSET_READ, bit, 0, 0, 0) == 0,
		"bounding drop did not reach the kernel");
	if (capng_get_caps_process())
		fail("read dropped bounding set");
	require(!capng_have_capability(CAPNG_BOUNDING_SET, bit),
		"procfs read did not reflect bounding drop");
	puts("PASS: library bounding drop agrees with prctl and procfs");
}

static void ambient_exec(const char *self)
{
#ifdef PR_CAP_AMBIENT
	int bit = available_bit();
	char value[16];

	if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, bit, 0, 0) < 0)
		unavailable("PR_CAP_AMBIENT_IS_SET");
	if (!(kernel_masks().e & (1ULL << CAP_SETPCAP))) {
		errno = EPERM;
		unavailable("ambient exec fixture requires CAP_SETPCAP");
	}
	/* Disable root's exec capability expansion so the ambient set is the
	 * independent reason this single bit becomes permitted and effective.
	 */
	if (prctl(PR_SET_SECUREBITS, SECBIT_NOROOT | SECBIT_NOROOT_LOCKED,
		  0, 0, 0))
		unavailable("PR_SET_SECUREBITS for ambient exec fixture");
	if (capng_get_caps_process())
		fail("read ambient setup state");
	capng_clear(CAPNG_SELECT_CAPS | CAPNG_SELECT_AMBIENT);
	if (capng_update(CAPNG_ADD, CAPNG_PERMITTED | CAPNG_INHERITABLE |
			 CAPNG_AMBIENT, bit) ||
	    capng_apply(CAPNG_SELECT_CAPS | CAPNG_SELECT_AMBIENT))
		fail("apply ambient fixture");
	snprintf(value, sizeof(value), "%d", bit);
	execl(self, self, "ambient-child", value, NULL);
	fail("exec ambient child");
#else
	(void)self;
	errno = ENOSYS;
	unavailable("ambient support absent from build headers");
#endif
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	alarm(30);
	if (!strcmp(argv[1], "probe-exec")) {
		struct __user_cap_header_struct h = {
			_LINUX_CAPABILITY_VERSION_3, 0
		};
		struct __user_cap_data_struct d[2] = { 0 };

		/* Real root stops bypassing build-user permissions after capset.
		 * Use the full staged path so inaccessible ancestors and noexec
		 * mounts are diagnosed before the exec-sensitive tests run.
		 */
		if (syscall(SYS_capset, &h, d))
			unavailable("drop capabilities for exec probe");
		execl(argv[0], argv[0], "exec-child", NULL);
		unavailable("execute staged helper without DAC capabilities");
	} else if (!strcmp(argv[1], "exec-child")) {
		puts("PASS: staged helper executable without DAC capabilities");
	} else if (!strcmp(argv[1], "probe-mount")) {
		mount_namespace();
		puts("PASS: private mount namespace available");
	} else if (!strcmp(argv[1], "probe-caps")) {
		int bit = available_bit();

		if (!(kernel_masks().e & (1ULL << CAP_SETPCAP))) {
			errno = EPERM;
			unavailable("effective CAP_SETPCAP for bounding/ambient tests");
		}
#ifdef PR_CAP_AMBIENT
		if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, bit, 0, 0) < 0)
			unavailable("ambient capability interface");
#else
		(void)bit;
		errno = ENOSYS;
		unavailable("ambient support absent from build headers");
#endif
		puts("PASS: capability transition prerequisites available");
	} else if (!strcmp(argv[1], "procfs"))
		procfs_recovery();
	else if (!strcmp(argv[1], "exit"))
		exited_target();
	else if (!strcmp(argv[1], "threads"))
		threads();
	else if (!strcmp(argv[1], "bounding"))
		bounding();
	else if (!strcmp(argv[1], "change-id"))
		change_id();
	else if (!strcmp(argv[1], "change-id-failure"))
		change_id_failure();
	else if (!strcmp(argv[1], "change-id-injected"))
		change_id_injected();
	else if (!strcmp(argv[1], "ambient"))
		ambient_exec("/proc/self/exe");
	else if (!strcmp(argv[1], "ambient-child") && argc == 3) {
		unsigned int bit = strtoul(argv[2], NULL, 10);
		struct masks m = kernel_masks();

		require(bit < 64, "invalid ambient fixture bit");
		require(m.e == (1ULL << bit) && m.p == (1ULL << bit) &&
			m.i == (1ULL << bit), "ambient exec installed wrong masks");
		compare_snapshot();
		require(capng_have_capability(CAPNG_AMBIENT, bit),
			"ambient bit lost across exec");
		puts("PASS: ambient exec propagation matches kernel credentials");
	} else
		return 2;
	return 0;
}
