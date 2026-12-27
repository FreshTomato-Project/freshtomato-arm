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

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* Dispatch adblock-tool subcommands. Any nonzero result aborts the build. */
int adblock_tool_main(int argc, char **argv)
{
	if (argc >= 2 && !strcmp(argv[1], "dedup"))
		return dedup(argc - 1, argv + 1);
	if (argc == 5 && !strcmp(argv[1], "whitelist"))
		return whitelist_file(argv[2], argv[3], argv[4]);
	return 1;
}
