# Developing FreshTomato

Start with the [build instructions](README.md). Run `make help` in the
selected build directory. Record the exact target and overrides so another
developer can reproduce the image.

## Find the source you need

| Target | Build directory |
|---|---|
| ARM SDK 6 | `release/src-rt-6.x.4708` |
| ARM SDK 7 | `release/src-rt-7.x.main/src` |
| ARM SDK 7.14 | `release/src-rt-7.14.114.x/src` |
| MIPS RT or RT-N | `release/src-rt` on the corresponding branch |
| MIPS RT-AC | `release/src-rt-6.x` |

Resolve symlinks before editing. The shared router sources live under
`release/src-rt-6.x.4708/router` on ARM and `release/src/router` on MIPS.
Paths below are relative to that router directory.

| If you change… | Follow the change through… |
|---|---|
| A saved setting | `www/` form, `httpd/` validation, NVRAM defaults, `rc/` consumer |
| A build option | Image recipe, `config_base`, `config/config.in`, package selection and installation |
| A status field | Producer, response encoding, decoder, initial render and refresh |
| A package | Package recipe, `patches/` series, build, install and cleanup |
| A device | Board detection, flash layout, interface mapping, LEDs, buttons and target documentation |

## Headers for new C files and ASP pages

Use these templates for new FreshTomato userspace `.c` files and complete
`.asp` pages. Leave existing headers intact when editing or moving files.
Preserve attribution and licensing terms when reusing code. Exclude generated
files, third-party sources, SDKs and kernel code.

Use the actual filename, year and copyright holder. Author credit is
optional, with or without an email address. Omit the example author line
unless you replace it with a real credit.

### C source files

Start with a block comment before any includes. Summarise the component
on the first text line. Add details where useful. For original FreshTomato
code under GPL version 2 or later, use the following notice.

```c
/*
 * adblock-tool.c: rc adblock-tool applet
 *
 * Prepare and compact private Adblock build files before publication.
 *
 * Copyright (C) 2026 FreshTomato
 * https://freshtomato.org/
 *
 * Author: Jane Doe <jane@example.org>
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
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */
```

### ASP pages

Put the filename and page purpose immediately inside the comment after
the doctype. Follow with one or two sentences describing what the user
can do on the page. Include the project name, copyright and website.
Retain all applicable notices. This example sets no new GUI license.

```html
<!DOCTYPE html>
<!--
	advanced-adblock-v3.asp: Adblock v3 configuration

	Choose blocklist sources, manage exceptions and schedule updates
	for DNS-based ad blocking.

	FreshTomato GUI
	Copyright (C) 2026 FreshTomato
	https://freshtomato.org/

	Author: Jane Doe <jane@example.org>
-->
<html lang="en-GB">
```

Keep each comment delimiter alone on its own line so `www/Makefile`
can strip the source header when installing the page. Do not insert
this HTML header into fragments or endpoints returning JavaScript,
JSON or other data.

## Keep builds portable

- Use C89/C90 syntax for FreshTomato userspace C. Declare variables at the
  start of the function and use block comments. Follow local conventions
  for kernel, vendor and imported code.
- Match surrounding indentation and braces. Keep logical lines intact in C,
  HTML, ASP and JavaScript. Wrap for length only above 200 columns. Wrap
  comment prose at about 80 columns.
- Briefly document each new function's purpose, arguments, result and
  significant side effects. One line is enough for simple helpers.
- Prefer existing helpers and bounded string operations. Check truncation
  when it could change a path, command or configuration value.
- Router shell scripts run under BusyBox ash. Verify the applets and options
  enabled for the target. Build-host utilities may be unavailable on the router.
- Reuse tomato.js and wireless.js where appropriate. Preserve supported
  browsers, including Firefox ESR 115. Validate settings on the server and
  preserve authentication and request ID checks.

## Follow an option into the image

Read `PLATFORM-SYMBOLS.md` before changing a selector. Update it in the same
commit if you add, remove, rename or redefine a build symbol. Run the catalogue
check in that document when available.

The image recipe modifies a copy of `config_base`. Kconfig then resolves
dependencies and choices. Inspect the resulting configuration before
drawing conclusions from the base file. For example, disabling DMZ also
makes MAC-based DMZ targeting unavailable. Check that the generated page,
server-side handling and firewall code agree in both configurations.

Edit tracked sources and build rules. Check paired BEGIN/END markers in
`www/` and `others/` against the corresponding Makefiles. Inspect the
installed output after filtering, especially around conditional JavaScript.

For package patches, apply all preceding patches first. Check each dry run
and actual application. A skipped patch can leave the overall build green.
Reverse the series in a disposable tree and verify that the original files
are restored. Repeat without a full clean.

## Every byte counts

Some supported routers have just 4 MB of flash. Even a small increase can
push a working image over the limit. Compare the final firmware image with
the space available in the device's firmware partition. The bootloader,
NVRAM and other partitions also take up flash.

When disabling an optional feature, check that its binaries, web components
and dependencies disappear from the image unless another feature needs them.

## Configuration and runtime state

NVRAM settings can change while a service is running. For example, a user
can edit a VPN policy before stopping the tunnel. Rebuilding the cleanup
commands from the new settings can leave the old routing rules in place.

During shutdown, restart or rollback, use the state established at startup
to remove only the resources owned by that instance. Avoid restarting
unrelated services or committing unchanged NVRAM values.

## Select tests for the risk

| Change | Useful checks |
|---|---|
| Optional feature | Build with and without it. Inspect installed binaries, libraries and pages. |
| Service lifecycle | Start twice, change settings, stop, restart and simulate partial failure. Check leftover processes, rules and files. |
| WAN or VPN routing | Renew DHCP, fail over and recover. Check existing and new connections, DNS and management access. |
| Web interface | Load old or empty settings, submit invalid input, save, reload and check periodic updates. |
| NVRAM | Check existing configurations, defaults, persistence after reboot and unnecessary commits. |
| Hardware support | Verify board revision, image size limit, recovery method, boot, port order, radios and settings persistence on a test device. |
| Size optimisation | Compare equivalent builds with the same toolchain and compression settings. Report binary and final image deltas separately. |

Whenever practical, run the same regression test before and after the fix.
Show that it reproduces the original failure and passes with the change.
If the test exposes a vulnerability, follow [SECURITY.md](SECURITY.md)
before sharing the reproducer or logs publicly.

> “It compiles” is a good start.\
> “It boots” is even better.\
> “It survives an NVRAM commit” is particularly appreciated.

Choose checks that exercise the changed behaviour. For disruptive tests,
use a test router with a recovery path. Record what you could verify in the
pull request. See [Contributing to FreshTomato](CONTRIBUTING.md).
