/*
 * adblock-tool.c: rc adblock-tool applet
 *
 * Prepare and compact private Adblock build files before publication.
 * Input files contain newline-terminated domains or configuration lines.
 *
 * Copyright (C) 2026 FreshTomato
 * https://freshtomato.org/
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston,
 * MA 02111-1307 USA
 *
 */


#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "rc.h"
#include <sys/mman.h>

#define MAX_SLOTS (1U << 21) /* 8 MiB of offsets */
#define MAX_PROBES 1024


/*
 * Mark duplicate lines in bits. Scan the same input for each hash partition
 * so that no second blockfile is needed. Return the unique byte count, or
 * zero on allocation failure, excessive collisions or invalid input.
 */
static unsigned mark_duplicates(const char *data, unsigned size, unsigned lines, unsigned char *bits, unsigned *duplicates)
{
	uint32_t *table, hash;
	unsigned slots, parts, part, pos, start, len, row, slot, step, probes, prev, bytes;

	slots = 256;
	while (slots < MAX_SLOTS && lines > slots - slots / 4)
		slots *= 2;
	parts = 1;
	while (lines > (slots - slots / 4) * parts)
		parts *= 2;

	table = malloc(slots * sizeof(*table));
	if (!table)
		return 0;

	bytes = size;
	*duplicates = 0;
	for (part = 0; part < parts; ++part) {
		memset(table, 0, slots * sizeof(*table));
		for (pos = row = 0; pos < size; ++row) {
			start = pos;
			hash = 2166136261U;
			while (pos < size && data[pos] != '\n') {
				hash ^= (unsigned char)data[pos++];
				hash *= 16777619U;
			}
			if (pos == size || row >= lines) {
				free(table);
				return 0;
			}
			len = ++pos - start;
			hash ^= hash >> 16;
			if ((hash & (parts - 1)) != part)
				continue;

			slot = (hash / parts) & (slots - 1);
			step = (hash >> 11) | 1U;
			for (probes = 0; table[slot]; ++probes) {
				if (probes == MAX_PROBES) {
					free(table);
					return 0;
				}
				prev = table[slot] - 1;
				/* Including the newline distinguishes a prefix match. */
				if (memcmp(data + prev, data + start, len) == 0) {
					bits[row >> 3] |= 1U << (row & 7);
					bytes -= len;
					++*duplicates;
					break;
				}
				slot = (slot + step) & (slots - 1);
			}
			if (!table[slot])
				table[slot] = start + 1;
		}
	}
	free(table);

	return bytes;
}

/*
 * adblock-tool dedup FILE [LIMIT]: retain first occurrences, dropping the oldest
 * complete lines only when a positive byte limit is supplied. Empty input
 * is valid only without a limit. Print input, duplicate and
 * trimmed line counts. On nonzero exit discard FILE, never publish it.
 */
static int dedup(int argc, char **argv)
{
	struct stat st;
	char *data, *end;
	unsigned char *bits;
	unsigned long limit = 0;
	unsigned size, lines = 0, duplicates = 0, trimmed = 0, bytes, row, pos, start, len, out;
	int fd, rc;

	if (argc != 2 && argc != 3)
		return 1;
	if (argc == 3) {
		if (argv[2][0] < '0' || argv[2][0] > '9')
			return 1;
		limit = strtoul(argv[2], &end, 10);
		if (*end || !limit || limit > 0x7fffffffUL)
			return 1;
	}

	fd = open(argv[1], O_RDWR | O_NOFOLLOW);
	if (fd < 0)
		return 1;
	rc = 1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_size < 0 || st.st_size > 0x7fffffffL)
		goto done;
	if (!st.st_size) {
		rc = (argc == 3);
		goto done;
	}
	size = st.st_size;
	data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (data == MAP_FAILED)
		goto done;

	if (data[size - 1] != '\n' || memchr(data, 0, size))
		goto unmap;
	for (pos = 0; pos < size; ++pos) {
		if (data[pos] == '\n')
			++lines;
	}
	bits = calloc((lines + 7) / 8, 1);
	if (!bits)
		goto unmap;
	bytes = mark_duplicates(data, size, lines, bits, &duplicates);
	if (!bytes)
		goto release;

	/* All comparisons are finished. The write cursor never passes the reader. */
	for (pos = row = out = 0; pos < size; ++row) {
		start = pos;
		while (pos < size && data[pos++] != '\n')
			;
		if (row >= lines || data[pos - 1] != '\n')
			goto release;
		if (bits[row >> 3] & (1U << (row & 7)))
			continue;

		len = pos - start;
		if (limit && bytes > limit) {
			bytes -= len;
			++trimmed;
			continue;
		}
		if (start != out)
			memmove(data + out, data + start, len);

		out += len;
	}
	if (out && out == bytes && (out == size || !ftruncate(fd, out)))
		rc = 0;
release:
	free(bits);
unmap:
	if (munmap(data, size))
		rc = 1;
done:
	if (close(fd) || rc)
		return 1;

	return printf("%u %u %u\n", lines, duplicates, trimmed) < 0 || fflush(stdout) != 0;
}

/* Only whitelist names and their ancestors are indexed, never the blocklist. */
#define NORMAL  1
#define STRICT  2
#define BLOCKED 4
#define SENT    8
#define MAX_RULE_BYTES (2U << 20)
#define MAX_RULE_SLOTS (1U << 19)

struct rule {
	const char *name;
	unsigned flags;
};

struct whitelist {
	struct rule *table;
	unsigned mask;
};

/* Find a DNS label suffix, returning an empty slot on miss or NULL on overload. */
static struct rule *lookup(const struct whitelist *wl, const char *name)
{
	const unsigned char *p;
	uint32_t h;
	unsigned i, n;
	struct rule *r;

	h = 2166136261U;
	for (p = (const unsigned char *)name; *p; ++p) {
		h ^= *p;
		h *= 16777619U;
	}
	i = (h ^ (h >> 16)) & wl->mask;
	for (n = 0; n < MAX_PROBES; ++n) {
		r = &wl->table[i];
		if (!r->name || !strcmp(r->name, name))
			return r;

		i = (i + 1) & wl->mask;
	}

	return NULL;
}

/* Return the next parent or NULL for a single label. */
static const char *parent_name(const char *name)
{
	const char *dot;

	dot = strchr(name, '.');

	return dot ? dot + 1 : NULL;
}

/* Fold ASCII case in place. Reject delimiters in generated DNS rules. */
static int fold_name(char *name)
{
	unsigned char *p;

	for (p = (unsigned char *)name; *p; ++p) {
		if (*p >= 'A' && *p <= 'Z')
			*p += 'a' - 'A';
		else if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '.' || *p == '-' || *p == '_'))
			return 1;
	}

	return p == (unsigned char *)name || p - (unsigned char *)name > 253;
}

/*
 * Split a private LF-terminated whitelist buffer into names. Each suffix
 * points into the same buffer until the caller frees the table and buffer.
 * Return nonzero on invalid data, allocation failure or excessive probing.
 */
static int index_rules(struct whitelist *wl, char *data, size_t size)
{
	unsigned count, slots, flags;
	char *p, *end, *next;
	const char *name;
	struct rule *r;

	end = data + size;
	if ((size && end[-1] != '\n') || memchr(data, 0, size))
		return 1;

	count = 0;
	for (p = data; p < end; ++p) {
		if (*p == '.' || *p == '\n')
			++count;
	}
	slots = 64;
	while (count > slots - slots / 4) {
		if (slots >= MAX_RULE_SLOTS)
			return 1;

		slots *= 2;
	}
	wl->mask = slots - 1;
	wl->table = calloc(slots, sizeof(*wl->table));
	if (!wl->table)
		return 1;

	for (p = data; p < end; p = next) {
		next = strchr(p, '\n');
		*next++ = 0;
		flags = *p == '%' ? STRICT : NORMAL;
		if (flags == STRICT)
			++p;

		if (fold_name(p) || *p == '.' || p[strlen(p) - 1] == '.' || strstr(p, ".."))
			return 1;

		for (name = p; name; name = parent_name(name)) {
			r = lookup(wl, name);

			if (!r)
				return 1;
			if (!r->name)
				r->name = name;
			if (name == p)
				r->flags |= flags;
		}
	}
	return 0;
}

/*
 * Return 1 to exclude a domain, 0 to emit it or -1 on lookup failure.
 * Remember only blocked ancestors needed for subsequent server exceptions.
 */
static int filter_name(const struct whitelist *wl, const char *domain)
{
	const char *name;
	struct rule *r, *exact;

	exact = lookup(wl, domain);
	if (!exact)
		return -1;
	if (exact->flags & (NORMAL | STRICT))
		return 1;

	for (name = parent_name(domain); name; name = parent_name(name)) {
		r = lookup(wl, name);
		if (!r)
			return -1;
		if (r->flags & NORMAL)
			return 1;
	}
	if (exact->name)
		exact->flags |= BLOCKED;

	return 0;
}

/* Append overrides in whitelist order. Return nonzero on any failed write. */
static int exceptions(const struct whitelist *wl, char *data, size_t size, FILE *out, unsigned *servers, unsigned *strict)
{
	char *p;
	const char *name, *parent;
	struct rule *r, *a;

	for (p = data; p < data + size; p += strlen(p) + 1) {
		name = *p == '%' ? p + 1 : p;
		r = lookup(wl, name);
		if (!r || !r->name)
			return 1;
		if (r->flags & SENT)
			continue;

		r->flags |= SENT;
		for (parent = parent_name(name); parent; parent = parent_name(parent)) {
			a = lookup(wl, parent);
			if (!a)
				return 1;

			if ((a->flags & BLOCKED) || ((a->flags & STRICT) && !(a->flags & NORMAL))) {
				if (fprintf(out, "server=/%s/#\n", name) < 0)
					return 1;
				++*servers;
				break;
			}
		}
		/* A leading dot alone also matches the apex in dnsmasq. */
		if ((r->flags & STRICT) && !(r->flags & NORMAL)) {
			if (fprintf(out, "local=/*.%s/\n", name) < 0)
				return 1;

			++*strict;
		}
	}

	return 0;
}

/*
 * whitelist INPUT RULES OUTPUT: stream bare domains to a new v2 file.
 * RULES has one normalized name per line, optionally prefixed with %.
 * Report input, excluded, skipped, local, server and wildcard row counts.
 * On failure discard only the private output created here.
 */
static int whitelist_file(const char *input, const char *rules, const char *output)
{
	struct whitelist wl = { NULL, 0 };
	struct stat st;
	char line[512], *data = NULL;
	FILE *in = NULL, *list = NULL, *out = NULL;
	unsigned rows = 0, excluded = 0, skipped = 0, emitted = 0, servers = 0, strict = 0;
	int fd, rc = 1, match, created = 0;
	size_t len, rules_len;

	list = fopen(rules, "r");
	if (!list || fstat(fileno(list), &st) || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > (long)MAX_RULE_BYTES)
		goto done;

	rules_len = len = st.st_size;
	data = malloc(len + 1);

	if (!data || fread(data, 1, len, list) != len || fgetc(list) != EOF || ferror(list) || index_rules(&wl, data, len))
		goto done;

	in = fopen(input, "r");
	if (!in || fstat(fileno(in), &st) || !S_ISREG(st.st_mode))
		goto done;

	fd = open(output, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0)
		goto done;

	created = 1;
	out = fdopen(fd, "w");
	if (!out) {
		close(fd);
		goto done;
	}
	while (fgets(line, sizeof(line), in)) {
		len = strlen(line);
		if (!len || line[len - 1] != '\n')
			goto done;

		line[--len] = 0;
		if (len && line[len - 1] == '\r')
			line[--len] = 0;

		++rows;
		if (!len || !strcasecmp(line, "localhost")) {
			++skipped;
			continue;
		}
		if (fold_name(line))
			goto done;

		match = filter_name(&wl, line);
		if (match < 0)
			goto done;

		if (match) {
			++excluded;
			continue;
		}
		if (fprintf(out, "local=/%s/\n", line) < 0)
			goto done;

		++emitted;
	}
	if (ferror(in) || !feof(in) || exceptions(&wl, data, rules_len, out, &servers, &strict))
		goto done;

	if (!emitted && !servers && !strict)
		goto done;

	rc = 0;
done:
	if (list)
		fclose(list);

	if (in)
		fclose(in);

	if (out && (ferror(out) || fflush(out)))
		rc = 1;

	if (out && fclose(out))
		rc = 1;

	free(wl.table);
	free(data);
	if (!rc && (printf("%u %u %u %u %u %u\n", rows, excluded, skipped, emitted, servers, strict) < 0 || fflush(stdout)))
		rc = 1;

	if (rc && created)
		unlink(output);

	return rc;
}

#ifdef TCONFIG_ADBLOCK3

/* A 253-byte domain, optional "*." prefix and one line terminator. */
#define MAX_RECORD 256
#define SORT_BYTES 8192

struct sort_work {
	char buf[SORT_BYTES];
	char *line[SORT_BYTES / 2];
};

/* Compare two pointers to normalized records in byte order. */
static int compare_lines(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Check one lower-case rule, including the optional prefix. Return 0 if valid. */
static int check_rule(const char *p, unsigned len)
{
	unsigned label = 0;
	char c;

	if (len >= 2 && p[0] == '*' && p[1] == '.') {
		p += 2;
		len -= 2;
	}
	else if (len && *p == '.') {
		++p;
		--len;
	}
	if (!len || len > 253)
		return 1;

	while (len--) {
		c = *p++;
		if (c == '.') {
			if (!label || p[-2] == '-')
				return 1;

			label = 0;
		}
		else if (++label > 63 || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || (c == '-' && label > 1)))
			return 1;
	}

	return !label || p[-1] == '-';
}

/*
 * Split NUL-terminated records in [lo, hi) on byte key at cut. Return
 * the first record of the upper partition. Save whole records totalling
 * at least two maximum lengths. The two gaps around unread data then
 * always have room for one full record on at least one side. Read from
 * the opposite end so either output direction is safe.
 */
static char *split_records(char *lo, char *hi, unsigned key, unsigned cut, char *buf)
{
	char *left, *right, *p, *end;
	size_t len;

	left = lo + 2 * MAX_RECORD;
	while (left[-1])
		++left;

	memcpy(buf, lo, left - lo);
	end = buf + (left - lo);
	right = hi;

	while (left < right) {
		if (hi - right >= MAX_RECORD) {
			p = left;
			len = strlen(p) + 1;
			left += len;
		}
		else {
			p = right - 1;
			while (p > left && p[-1])
				--p;

			len = right - p;
			right = p;
		}
		if ((unsigned char)p[key] < cut) {
			memmove(lo, p, len);
			lo += len;
		}
		else {
			hi -= len;
			memmove(hi, p, len);
		}
	}
	for (p = buf; p < end; p += len) {
		len = strlen(p) + 1;
		if ((unsigned char)p[key] < cut) {
			memcpy(lo, p, len);
			lo += len;
		}
		else {
			hi -= len;
			memcpy(hi, p, len);
		}
	}

	return lo;
}

/*
 * Sort [lo, hi) in place using shared scratch space. Skip the common
 * prefix up to key. Recurse only into the smaller half by byte count.
 */
static void sort_records(char *lo, char *hi, unsigned key, struct sort_work *work)
{
	char *p, *mid;
	unsigned i, n, low, high, c;
	size_t len;

	while (hi - lo > SORT_BYTES) {
		/* Find the first differing byte and its range in one scan. */
		i = strlen(lo);
		low = high = 0;
		for (p = lo + i + 1; p < hi; p += strlen(p) + 1) {
			n = key;
			while (n < i && p[n] == lo[n])
				++n;

			if (n < i) {
				i = n;
				low = high = (unsigned char)lo[i];
			}
			c = (unsigned char)p[i];
			if (c < low)
				low = c;
			if (c > high)
				high = c;
		}
		if (low == high)
			return;

		key = i;
		mid = split_records(lo, hi, key, (low + high + 1) / 2, work->buf);
		if (mid - lo < hi - mid) {
			sort_records(lo, mid, key, work);
			lo = mid;
		}
		else {
			sort_records(mid, hi, key, work);
			hi = mid;
		}
	}

	/* Every validated line occupies at least two bytes. */
	memcpy(work->buf, lo, hi - lo);
	n = 0;
	for (p = work->buf; p < work->buf + (hi - lo); p += strlen(p) + 1)
		work->line[n++] = p;

	qsort(work->line, n, sizeof(work->line[0]), compare_lines);
	for (i = 0; i < n; ++i) {
		len = strlen(work->line[i]) + 1;
		memcpy(lo, work->line[i], len);
		lo += len;
	}
}

/*
 * Filter strict descendants of the roots in path. Compact the private
 * NUL-separated mapping in input order and update size on success.
 * Only the small custom root list needs a separate index.
 */
static int prune_records(char *data, unsigned *size, const char *path)
{
	struct stat st;
	FILE *fp;
	char *buf = NULL, **roots = NULL, *p, *name, *out, *end;
	unsigned count = 0, i;
	size_t len;
	int rc = 1;

	fp = fopen(path, "r");
	if (!fp)
		return 1;

	if (fstat(fileno(fp), &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > (long)MAX_RULE_BYTES)
		goto done;

	len = st.st_size;
	buf = malloc(len);
	if (!buf || fread(buf, 1, len, fp) != len || buf[len - 1] != '\n' || memchr(buf, 0, len))
		goto done;

	for (i = 0; i < len; ++i) {
		if (buf[i] == '\n') {
			buf[i] = 0;
			++count;
		}
	}
	roots = malloc(count * sizeof(*roots));
	if (!roots)
		goto done;

	p = buf;
	for (i = 0; i < count; ++i) {
		roots[i] = p;
		len = strlen(p);
		if (check_rule(p, len))
			goto done;

		p += len + 1;
	}
	qsort(roots, count, sizeof(*roots), compare_lines);
	end = data + *size;
	out = data;
	for (p = data; p < end; p += len) {
		len = strlen(p) + 1;
		name = p;
		while ((name = strchr(name, '.')) != NULL) {
			++name;
			if (bsearch(&name, roots, count, sizeof(*roots), compare_lines))
				break;
		}
		if (!name) {
			memmove(out, p, len);
			out += len;
		}
	}
	*size = out - data;
	rc = 0;
done:
	free(roots);
	free(buf);

	return fclose(fp) || rc;
}

/*
 * Sort FILE and compact equal neighbours, or prune it with ROOTS
 * without reordering. Sort prints input, duplicate and trimmed counts
 * in the same format as dedup. It never trims by size. FILE must be a
 * disposable, exclusively owned build file. Never pass an active list.
 * Return nonzero on any failure. The caller must then discard FILE.
 */
static int process_rules(const char *file, const char *roots)
{
	struct sort_work *work;
	struct stat st;
	char *data, *p, *prev = NULL;
	unsigned i, size, start = 0, len, out = 0, last = 0, lines = 0, duplicates = 0;
	int fd, sorted = 1, rc = 1;

	fd = open(file, O_RDWR | O_NOFOLLOW);
	if (fd < 0)
		return 1;

	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_size <= 0 || st.st_size > 0x7fffffffL)
		goto done;

	size = st.st_size;
	data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (data == MAP_FAILED)
		goto done;

	if (data[size - 1] != '\n' || memchr(data, 0, size))
		goto unmap;
	for (i = 0; i < size; ++i) {
		if (data[i] != '\n')
			continue;

		p = data + start;
		if (check_rule(p, i - start))
			goto unmap;

		data[i] = 0;
		if (sorted && prev && strcmp(prev, p) > 0)
			sorted = 0;

		prev = p;
		++lines;
		start = i + 1;
	}
	if (roots) {
		if (prune_records(data, &size, roots))
			goto unmap;
	}
	else if (!sorted) {
		work = malloc(sizeof(*work));
		if (!work)
			goto unmap;

		sort_records(data, data + size, 0, work);
		free(work);
	}
	/* Restore LF while compacting. The write cursor never passes i. */
	for (i = 0; i < size; i += len) {
		len = strlen(data + i) + 1;
		data[i + len - 1] = '\n';
		if (!roots && last == len && !memcmp(data + out - last, data + i, len)) {
			++duplicates;
			continue;
		}
		if (out != i)
			memmove(data + out, data + i, len);

		out += len;
		last = len;
	}
	size = out;
	rc = 0;
unmap:
	if (munmap(data, st.st_size))
		rc = 1;

	if (!rc && (off_t)size != st.st_size && ftruncate(fd, size))
		rc = 1;
done:
	if (close(fd) || rc)
		return 1;

	return !roots && (printf("%u %u 0\n", lines, duplicates) < 0 || fflush(stdout));
}

/* Normalize a complete domain token in place. Return zero for a usable rule. */
static int normalize_rule(char *name)
{
	char *base, *tld, *p;
	size_t len;

	base = name;
	if (!strncmp(base, "*.", 2))
		base += 2;
	else if (*base == '.')
		++base;

	len = strlen(base);
	if (len && base[len - 1] == '.')
		base[--len] = 0;

	if (fold_name(base) || strchr(base, '_') || check_rule(base, len) || *base == '.')
		return 1;

	tld = strrchr(base, '.');
	if (!tld || !tld[1] || !tld[2])
		return 1;

	if (!strncmp(++tld, "xn--", 4))
		return 0;

	for (p = tld; *p; ++p) {
		if (*p < 'a' || *p > 'z')
			return 1;
	}

	return 0;
}

/* Append normalized records from input to private output. A roots path enables
 * custom +rules. Allow mode accepts legacy %. Print accepted and rejected
 * counts. On failure discard the working files.
 */
static int extract_rules(const char *input, const char *output, const char *roots, int allow)
{
	FILE *in, *out = NULL, *prune = NULL;
	struct stat src, dst, aux;
	char line[4096], *name, *next, *end, *save;
	unsigned char addr[16];
	unsigned len = 0, accepted = 0, rejected = 0;
	int c, bad = 0, plus, hosts, rc = 1;

	if (!(in = fopen(input, "r")))
		return 1;

	if (fstat(fileno(in), &src) || !S_ISREG(src.st_mode))
		goto done;

	if (!(out = fopen(output, "a")) || fstat(fileno(out), &dst) || !S_ISREG(dst.st_mode) || (src.st_dev == dst.st_dev && src.st_ino == dst.st_ino))
		goto done;

	if (roots && (!(prune = fopen(roots, "a")) || fstat(fileno(prune), &aux) || !S_ISREG(aux.st_mode) ||
	    (src.st_dev == aux.st_dev && src.st_ino == aux.st_ino) || (dst.st_dev == aux.st_dev && dst.st_ino == aux.st_ino)))
		goto done;
	do {
		c = getc(in);
		if (c != EOF && c != '\n') {
			if (!c || len >= sizeof(line) - 1)
				bad = 1;
			else
				line[len++] = c;

			continue;
		}
		line[len] = 0;
		len = 0;
		if (bad) {
			bad = 0;
			++rejected;
			continue;
		}
		if (!allow && !roots) {
			name = line + strspn(line, " \t");
			if (*name == '<' || (*name == '[' && strchr(name, ']')))
				goto done;
		}
		line[strcspn(line, "#!")] = 0;
		name = strtok_r(line, " \t\r", &save);
		if (!name)
			continue;

		hosts = 0;
		if (!allow && !roots && (next = strtok_r(NULL, " \t\r", &save)) != NULL) {
			hosts = inet_pton(AF_INET, name, addr) == 1 || inet_pton(AF_INET6, name, addr) == 1;
			if (hosts)
				name = next;
			else {
				++rejected;
				continue;
			}
		}
		do {
			plus = roots && *name == '+';
			if (plus || (allow && *name == '%'))
				++name;

			if (!hosts && (!strncmp(name, "https://", 8) || !strncmp(name, "http://", 7))) {
				name = strstr(name, "://") + 3;
				end = name + strcspn(name, "/?");
				*end = 0;
			}
			if (normalize_rule(name))
				++rejected;
			else {
				if (fprintf(out, "%s\n", name) < 0 || (plus && fprintf(prune, "%s\n", name) < 0))
					goto done;
				++accepted;
			}
			name = strtok_r(NULL, " \t\r", &save);
		} while (name);
	} while (c != EOF);
	rc = ferror(in) || ferror(out) || (prune && ferror(prune));
done:
	if (fclose(in))
		rc = 1;
	if (out && fclose(out))
		rc = 1;
	if (prune && fclose(prune))
		rc = 1;

	return rc || printf("%u %u\n", accepted, rejected) < 0 || fflush(stdout);
}
#endif /* TCONFIG_ADBLOCK3 */

/*
 * ---------------------------------------------------------------------------
 * adblock_tool_main - prepare and compact Adblock domain lists.
 *
 * Entry point of the adblock-tool applet provided by rc. Implements the
 * processing operations shared by Adblock v2 and v3, together with additional
 * commands available when TCONFIG_ADBLOCK3 is enabled.
 *
 * Arguments:
 *   argc       Number of arguments, including the applet name.
 *   argv[0]    Applet name ("adblock-tool").
 *   argv[1]    Subcommand, as described below.
 *   argv[2..]  Subcommand-specific arguments.
 *
 * Common commands:
 *
 *   adblock-tool dedup FILE [LIMIT]
 *
 *     Remove duplicate lines from FILE in place, preserving the original
 *     order and retaining the first occurrence of each line.
 *     LIMIT is an optional positive decimal byte limit (1..2147483647).
 *     If necessary, discard the oldest complete lines after deduplication
 *     until the remaining data fits within LIMIT.
 *     Empty input is accepted only when LIMIT is omitted.
 *
 *     stdout: input_lines duplicates trimmed_lines
 *
 *   adblock-tool whitelist INPUT RULES OUTPUT
 *
 *     Read bare domains from INPUT and apply the exceptions in RULES.
 *     A plain exception covers the domain and its descendants. A leading
 *     '%' restricts the exception to the exact domain.
 *     Generate a new Adblock v2 dnsmasq configuration in OUTPUT, including
 *     local directives and any required server and wildcard overrides.
 *     OUTPUT must not already exist.
 *
 *     stdout: input_lines excluded skipped local server wildcard
 *
 * Additional commands available with TCONFIG_ADBLOCK3:
 *
 *   adblock-tool extract INPUT OUTPUT
 *
 *     Extract and normalize domains from a domain list or hosts file.
 *     Accept IPv4 and IPv6 hosts entries, including multiple aliases.
 *     Preserve supported plain, ".domain" and "*.domain" rules.
 *     Append accepted rules to OUTPUT in input order.
 *
 *     stdout: accepted rejected
 *
 *   adblock-tool allow INPUT OUTPUT
 *
 *     Normalize whitelist entries and append them to OUTPUT.
 *     Accept the legacy '%' prefix for exact domain exceptions.
 *
 *     stdout: accepted rejected
 *
 *   adblock-tool custom INPUT OUTPUT ROOTS
 *
 *     Normalize custom blacklist entries and append them to OUTPUT.
 *     Strip the leading '+' from custom root rules and additionally
 *     append these rules to ROOTS for subsequent pruning.
 *
 *     stdout: accepted rejected
 *
 *   adblock-tool prune FILE ROOTS
 *
 *     Remove strict descendants of the domains listed in ROOTS from FILE
 *     in place. Preserve the root domains and the original record order.
 *     ROOTS must contain normalized, newline-terminated rules.
 *
 *     stdout: none
 *
 *   adblock-tool sort FILE
 *
 *     Sort normalized rules in place in ascending byte order and remove
 *     adjacent duplicates. Produce the ordered list required by dnsmasq
 *     block-file and allow-file lookups. No size limit is applied.
 *
 *     stdout: input_lines duplicates 0
 *
 * File handling:
 *   Use regular files and LF-terminated records for intermediate lists.
 *   INPUT, OUTPUT and ROOTS must refer to distinct files where applicable.
 *   The extract, allow and custom commands append to their destinations.
 *   The dedup, prune and sort commands modify FILE in place.
 *
 *   All writable files must be private, exclusively owned build files.
 *   Never modify a published list or a file currently mapped by dnsmasq.
 *   The caller is responsible for serialization and final publication.
 *
 * Return value:
 *   0  Operation completed successfully.
 *   1  Invalid arguments, unsupported command, invalid file or data,
 *      allocation failure, resource limit or I/O error.
 *
 * Successful commands reporting statistics write one line of space-
 * separated decimal counters to stdout. Rejected extraction entries are
 * reported through the counters and do not necessarily cause failure.
 * The caller must check both the exit status and the reported counters
 * where applicable, and discard affected working files on failure.
 * ---------------------------------------------------------------------------
 */
int adblock_tool_main(int argc, char **argv){
#ifdef TCONFIG_ADBLOCK3
	if (argc == 4 && (!strcmp(argv[1], "extract") || !strcmp(argv[1], "allow")))
		return extract_rules(argv[2], argv[3], NULL, !strcmp(argv[1], "allow"));
	if (argc == 5 && !strcmp(argv[1], "custom"))
		return extract_rules(argv[2], argv[3], argv[4], 0);
	if (argc == 3 && !strcmp(argv[1], "sort"))
		return process_rules(argv[2], NULL);
	if (argc == 4 && !strcmp(argv[1], "prune"))
		return process_rules(argv[2], argv[3]);
#endif
	if (argc >= 2 && !strcmp(argv[1], "dedup"))
		return dedup(argc - 1, argv + 1);
	if (argc == 5 && !strcmp(argv[1], "whitelist"))
		return whitelist_file(argv[2], argv[3], argv[4]);

	return 1;
}
