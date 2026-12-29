/*
 * version.c: Firmware version strings
 *
 * Expose the full version, build time and short version to userspace.
 *
 * Included in Tomato 1.21.
 * Source: freshtomato-mips d219bcc8c08e
 *
 * https://freshtomato.org/
 */

#include "shared.h"
#include "tomato_version.h"

const char *tomato_version = TOMATO_VERSION;
const char *tomato_buildtime = TOMATO_BUILDTIME;
const char *tomato_shortver = TOMATO_SHORTVER;
