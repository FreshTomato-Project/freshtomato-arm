/*****************************************************************************\
*  _  _       _          _              ___                                   *
* | || | ___ | |_  _ __ | | _  _  __ _ |_  )                                  *
* | __ |/ _ \|  _|| '_ \| || || |/ _` | / /                                   *
* |_||_|\___/ \__|| .__/|_| \_,_|\__, |/___|                                  *
*                 |_|            |___/                                        *
\*****************************************************************************/

#include <stdlib.h>
#include <stdio.h>

/**
 * A malloc wrapper. Exits if no memory.
 *
 * @1 Ammount of memory to allocate
 *
 * Returns: Pointer to freshly allocated memory
 */
#if !defined(CONFIG_TOOLCHAIN53) && !defined(CONFIG_TOOLCHAIN73) && !defined(CONFIG_TOOLCHAIN75)
inline void *xmalloc(size_t size) {
#else
extern inline void *xmalloc(size_t size) {
#endif
	void *ptr;
	ptr = malloc(size);
	if (ptr == NULL) {
		fprintf(stderr, "MALLOC FAILURE!\n");
		exit(127);
	}
	return ptr;
}

/**
 * A realloc wrapper. Exits if no memory.
 *
 * @1 Old pointer
 * @2 Ammount of memory to allocate
 *
 * Returns: Pointer to reallocated memory
 */
#if !defined(CONFIG_TOOLCHAIN53) && !defined(CONFIG_TOOLCHAIN73) && !defined(CONFIG_TOOLCHAIN75)
inline void *xrealloc(void *inptr, size_t size) {
#else
extern inline void *xrealloc(void *inptr, size_t size) {
#endif
	void *ptr;
	ptr = realloc(inptr, size);
	if (ptr == NULL) {
		fprintf(stderr, "MALLOC FAILURE!\n");
		exit(127);
	}
	return ptr;
}
