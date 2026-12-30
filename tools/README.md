# FreshTomato tools

Run these commands from the **repository root** on a Linux host with Python 3,
Git, GNU Make and GNU patch. No router toolchain is needed for these checks.

| I want to… | Tool |
| --- | --- |
| Preview the PR review summary | [review-pr.py](ci/review-pr.py) |
| Check a new or renamed `TCONFIG_*` symbol | [check-platform-symbols.py](ci/check-platform-symbols.py) |
| Compare ARM and MIPS | [compare-platforms.py](ci/compare-platforms.py) |
| Check tomato.cgi form fields | [check-form-fields.py](ci/check-form-fields.py) |
| Check factory defaults against httpd | [check-defaults.py](ci/check-defaults.py) |
| Compare NVRAM names | [check-nvram.py](ci/check-nvram.py) |
| Check BEGIN/END blocks | [check-blocks.py](ci/check-blocks.py) |
| Check GUI calls against httpd | [check-asp.py](ci/check-asp.py) |
| Check GUI JavaScript | [check-www.js](ci/check-www.js) |
| Check shell syntax | [check-shell.py](ci/check-shell.py) |
| Find unknown router symbols | [check-symbol-usage.py](ci/check-symbol-usage.py) |
| Check package selection rules | [check-patch-policy.py](ci/check-patch-policy.py) |
| Check local GUI links | [check-www-links.py](ci/check-www-links.py) |
| Check GUI service commands | [check-services.py](ci/check-services.py) |
| Test a package patch series | [check-patches.py](ci/check-patches.py) |
| Update patches after importing new sources | [refresh-patches.py](refresh-patches.py) |
| Copy a patch-only commit between ARM and MIPS | [port-patches.py](port-patches.py) |

## Preview a pull request

Use the merge base of your target branch. Substitute `origin/mips-master` or
`origin/mips-RT-AC` for MIPS.

```sh
python3 tools/ci/review-pr.py --base "$(git merge-base HEAD origin/arm-master)"
python3 tools/ci/tests/test_review_pr.py
```

The report includes committed, staged and unstaged changes to tracked files.
Stage new files to include them. Moves count as a deletion and an addition.
The FreshTomato file headers workflow uses the first parent of the PR test
merge and writes the report to the Actions run summary. No PR comment is posted.

Suggestions come from paths. They cannot tell whether a feature actually works.
Review possible build products, local configuration and patch leftovers before
merging. A vendor object may be intentional. Git checks added lines for whitespace
and conflict markers in maintained code and tooling, excluding Markdown and
patch payloads. Each list shows up to 12 items. Use `git diff --check BASE`
to inspect the full diff against your chosen base. Review hints are advisory.

## Compare firmware sizes

Measure final images under identical toolchain, configuration and compression
settings. Explicit file pairs must be equivalent builds of the same format.
The tool checks extensions and trusts your choice of hardware and variant.

```sh
python3 tools/ci/image-size.py new.trx --baseline old.trx
python3 tools/ci/image-size.py new.trx --limit "$MAX_FILE_BYTES"
python3 tools/ci/image-size.py new.trx --baseline old.trx --max-growth 4096
```

Set MAX_FILE_BYTES to a verified maximum for the exact final file, device
revision and upgrade method. Account for wrappers, padding and reserved
space. Total flash capacity is unsuitable. Free means file budget left in
bytes. A negative number indicates an overrun. A size check cannot establish
that an image is valid or safe to flash.

### Keep a baseline before rebuilding

```sh
python3 tools/ci/image-size.py image/ --tag 2026.6 --save /tmp/before.json
python3 tools/ci/image-size.py image/ --tag 2026.6.005-samba-0019 --baseline /tmp/before.json
```

Use a clean output directory. Directory scans include regular, non-symlink
freshtomato-* files ending in .trx, .bin, .chk or .img directly inside it.
Archives and intermediate linux-lzma.trx are skipped. Omit both tags for
identical names. For two directories use --baseline OLD --base-tag OLD_TAG
and --tag NEW_TAG. The exact hyphen-delimited tag becomes @ in each name.
Retain model, SDK, target and NVRAM size in the matching key.

Snapshots store only filenames and byte counts. Choose a new .json path
each time. A snapshot is written even when a budget fails. For --limits,
create a separate JSON object using the same keys with verified maximum
byte counts. Extra limits are ignored. Missing limits fail the check.

Exit 0 means the selected checks passed, 1 means a budget failed or no
names matched, and 2 means invalid input. Partial matches show NEW and
MISSING. With --max-growth every row must be paired. Use --max-growth 0
to flag any increase. Run the tests without firmware or a toolchain with
`python3 tools/ci/tests/test_image_size.py`.

## New C and ASP headers

Use the [templates](../DEVELOPING.md) and run [check-file-headers.py](ci/check-file-headers.py)
from the repository root. Stage new files first. The checker reads working tree contents.

```sh
python3 tools/ci/check-file-headers.py --base HEAD
python3 tools/ci/check-file-headers.py --base "$(git merge-base HEAD origin/arm-master)"
python3 tools/ci/check-file-headers.py --all
python3 tools/ci/check-file-headers.py --all --summary
python3 tools/ci/check-file-headers.py --all mdu
python3 tools/ci/check-file-headers.py --all httpd shared --summary
```

Substitute your target branch for `origin/arm-master`. The first command checks local
additions. The second includes committed additions on your branch. PRs check additions
against the first parent of the test merge. Git-detected renames and edits are skipped.
`--all` reports historical findings without failing on them. In CI,
`--all --enforce` fails on findings or an empty
selection. CI uses it alongside the stricter check for new files.

Use bare router directory names to limit an audit. The report lists matching
files too. Add `--summary` to suppress file names. Counts distinguish standard
headers, otherwise conforming headers with the short GPL notice used by MDU,
C headers with documented origin but unconfirmed license, other opening
comments (including SPDX notices) and files
without a complete opening comment. A template difference does not establish
that a license is missing. Preserve existing terms when updating headers.

For historical C files, the audit recognises both of these lines in the
opening comment when it detects no license notice:

```c
 * Original author: Jean-Yves Avenard (2011)
 * Introduced in commit 8503cd40db11 (SNMP - wanuptime utility).
```

This category keeps the unresolved license visible without counting the
missing GPL and copyright lines as template defects. Other checks still
apply. Verify the source commit manually. The checker only recognises the
format and cannot establish authorship, ownership or licensing.

For C sources, the audit reads consecutive opening comments, including
SPDX lines. It recognises older copyright formats and reports explicit
restrictions, alternative notices, vendor disclaimers and historical
credits separately. A modification credit alone does not identify the
original holder. Recognition is heuristic and does not establish a license.

An unconfirmed license stays visible in the category counts. For these
historical headers the absence of the current GPL template alone does not
count as a defect. Review the notices before reusing code. Missing titles,
project links and unrecognised credits still appear as findings. Use
`--all --origins` to investigate missing credits in a full clone.

Filters and summaries are audit-only so PR checks always cover all modules.

The checker covers userspace C under the router modules listed in `MODULES` and
complete ASP pages under `www`. It recognises pages by a doctype, html, head or body
tag at the start of a line. Review skipped fragments manually if in doubt.
Maintain the directory exclusions for imported and generated code. For legitimate
license exceptions, preserve the original notice and review the scope of the check.

## Run the checks locally

```sh
python3 tools/ci/check-platform-symbols.py
python3 tools/ci/check-patches.py dnsmasq
python3 tools/ci/check-patches.py busybox samba3 openssl
```

The symbol check expects each name exactly once in `router/config/config.in`,
`router/config_base` and the shared catalogue in `router/PLATFORM-SYMBOLS.md`.
A count of zero means a missing entry. The check compares names only, so review
defaults and descriptions yourself.

For package tools, use the directory name under `router/patches/`. Start with
**unpatched package sources** and stop any build using that tree. The tools
work on temporary copies. A previous build may have applied the patches already.

### Compare ARM and MIPS

From the ARM repository, point the script at the MIPS checkout (or vice versa).

```sh
python3 tools/ci/compare-platforms.py ../freshtomato-mips
python3 tools/ci/compare-platforms.py ../freshtomato-mips --strict
```

The report compares the two local HEAD commits without fetching or writing
files. Check the printed commit IDs first. Staged and uncommitted changes
are ignored. Git file modes and object IDs are compared for router/patches
(including series.mk), router/PLATFORM-SYMBOLS.md, .github/workflows and
tools, except the MIPS toolchain in tools/brcm and its tools/README.TXT.
Differences are informational unless you select `--strict`.

In Actions, run **FreshTomato ARM and MIPS comparison** from either
repository. It compares the selected revision with the other platform's
main development branch. Select mips-RT-AC in the MIPS repository to compare
that branch with arm-master. The daily report runs from ARM at 04:17 UTC.
Review differences before porting changes. Shared patches can target
different upstream source revisions.

### Review companion changes

From a feature branch targeting ARM, compare committed changes to a local
MIPS checkout. Update the peer checkout first and verify its branch.

```sh
python3 tools/ci/compare-platforms.py ../freshtomato-mips --pr-base "$(git merge-base HEAD origin/arm-master)"
python3 tools/ci/tests/test_pr_platforms.py
```

This advisory mode also accepts two MIPS checkouts. It extends the usual
scope to maintained router modules, router/Makefile, config/config.in and
config_base. It ignores uncommitted edits and treats moves as delete plus
add. It compares paths, Git modes and object IDs, without building firmware.

**FreshTomato companion changes** compares a PR test merge to its first
parent and checks both other public branch tips. A manual run checks the
selected branch's last commit against its first parent. Open the Actions
summary and check the commit IDs. Branch tips can change between runs.

- **Check matching change/deletion** means the peer matches the old file.
  Review these first. A platform-specific change can be intentional.
- **Already aligned** includes files absent on both sides after deletion.
- Prior differences and missing paths need separate review. Check upstream
  package versions before porting a patch.

Each group shows up to 20 paths. Aligned files are counted only. Differences
do not fail CI. A fetch warning means the comparison is incomplete.

### Check tomato.cgi form fields

```sh
python3 tools/ci/check-form-fields.py
python3 tools/ci/check-form-fields.py --verbose
python3 tools/ci/check-form-fields.py --strict
```

Compare literal HTML control names and JavaScript field descriptors in
ASP forms targeting `tomato.cgi` with `nvset_list` in `httpd/tomato.c`.
The check expands indexed macros, recognizes wireless prefixes and
includes password and access restriction fields from `save_variables()`.

The scanner skips names starting with `_` or `f_`. Use `--verbose` to see
page-specific exceptions and their purpose. Only names are reported.
Review the submit handler before renaming a field. Names built at runtime,
standalone scripts, disabled controls and feature guards are not evaluated.
A match does not establish that a specific build saves the field.

CI uses `--strict` and fails on unknown names. Omit it for a local report.
Missing inputs or unrecognized main tables fail in both modes.

### Compare GUI and httpd limits

```sh
python3 tools/ci/check-form-fields.py --limits
python3 tools/ci/check-form-fields.py --limits --verbose
python3 tools/ci/check-form-fields.py --limits --strict
```

The second form check reports literal GUI bounds that allow values
outside the corresponding httpd interval. Use `--verbose` to include
narrower GUI bounds. CI uses `--limits --strict` and fails on wider
GUI bounds. Narrower bounds remain informational. Omit `--strict` for
a local report or omit `--limits` to check field names separately.

The scanner matches literal IDs in `v_range`, `v_port` and `v_length`
calls to form controls. It reads the port interval from `tomato.js`.
It compares explicit pairs of bounds and single-line text/password
`maxlen` or HTML `maxlength` declarations. A maximum alone says nothing
about the minimum. Numeric fields are compared by value, not digit count.

Review each finding in the submit handler. Conditional checks, dynamic
names, expressions and fields with conflicting server bounds can limit
coverage. ASCII text is the baseline. JavaScript counts UTF-16 code
units while httpd counts bytes after any text normalization.

### Check factory defaults against httpd

```sh
python3 tools/ci/check-defaults.py
python3 tools/ci/check-defaults.py --verbose
python3 tools/ci/check-defaults.py --strict
```

Compare keys shared by `router_defaults` in `shared/defaults.c` and
`nvset_list` in `httpd/tomato.c`. The scanner expands indexed blocks
and checks literal strings against numeric ranges, byte lengths and
IP address rules. It removes carriage returns for `V_TEXT`. Reports
show names and source locations without printing default values.

The legacy `wl_antdiv` default of `-1` is reported as a known exception
only with `V_RANGE(0, 3)`. The MIPS form offers 3 for automatic selection
and ARM omits the control. This exception makes no assumption about how
a driver interprets the stored value.

Use `--strict` to fail on unexpected nonempty mismatches. CI remains
advisory. Empty defaults rejected by httpd are counted separately.
Use `--verbose` to list them along with conflicting variants and
unsupported expressions. Entries without constraints are counted only.

Check the installed form and initialization code before changing a
default. A page may fill in an empty value, omit a disabled control or
send a different representation. This source check combines feature
branches and does not model board overrides or run a factory reset.

### Review NVRAM changes

Run from the repository root after committing your changes.

```sh
python3 tools/ci/review-nvram.py --base HEAD^1
python3 tools/ci/review-nvram.py --base "$(git merge-base HEAD origin/arm-master)"
python3 tools/ci/tests/test_review_nvram.py
```

Use the appropriate MIPS target branch when applicable. The NVRAM audit
summary uses the first parent of the test merge on PRs and the first parent
of the selected tip on manual runs. Findings are advisory. A failed parse
requires inspection. Push checks keep their existing scope.

The report compares sets of source expressions per table and key in
shared/defaults.c. It reuses the indexed block parser from check-defaults.py.
Removed keys refer to base lines. Other locations refer to HEAD. Macro rows
can share a line number. No values are displayed.

Literal migrate_nv calls in rc/format.c are evidence to review, including
pre-existing calls. A possible rename requires similar names, matching
numeric indices, identical expressions and an unambiguous pairing in one
table. Large comparisons skip guesses. Check generated migrations manually.

This is a source comparison. Conditional branches are pooled, so guard-only
changes or swapped variants may be missed. Changes in external macros,
runtime keys and arbitrary C initializers are outside its scope. Test upgrades
with saved settings, reboot and verify factory defaults separately.

### Compare NVRAM names

```sh
python3 tools/ci/check-nvram.py
python3 tools/ci/check-nvram.py --verbose
```

Compare defaults in `shared/defaults.c` and validation in `httpd/tomato.c`
with common literal NVRAM calls in top-level C files and headers in `rc`,
`shared` and `httpd`, plus ASP and JavaScript references in `www`.
Also scan C and headers recursively in others, rom, mdu, cstats, rstats,
mssl, nvram, nvram_arm, taskset, wanuptime and openvpn_plugin_auth_nvram
where present. In others and rom, check literal nvram get/set/unset and
NG/NS in shell scripts, including extensionless scripts and profile.
Recognize literal web properties emitted by httpd/nvram.c separately.
Infer the primary WAN spelling for prefix_nvram_* calls with a literal
suffix and a prefix argument named `prefix` in rc/wan.c, ppp.c and dhcp.c.
This heuristic does not establish which unit is active.

The report shows possible duplicates within a table or macro, web-only
names and close spellings. Use `--verbose` for all unmatched groups.
Locations point to the first occurrence. No NVRAM values are printed.

A star represents a macro index. Counts include all build variants.
Opposite branches of the same conditional are excluded from duplicate
pairs. The scanner works line by line and cannot resolve arbitrary macros,
generated names or all comments. Check the call site and feature guards
before changing anything. Hardware keys and runtime state often have no
default, and web code may create its own properties.

The GitHub Actions summary is advisory. Findings do not fail a build.
Missing input trees, unrecognized main tables and script errors fail the job.

### Review potentially unused NVRAM defaults

```sh
python3 tools/ci/check-nvram.py --orphans
python3 tools/ci/check-nvram.py --orphans --verbose
```

Start with defaults that have no matching validator, direct read, write
or web reference in the NVRAM audit. Look for whole names passed to
helpers or macros in the same source files and available wlconf C sources.
The CI summary lists review candidates and entries found only inside
literal `#if 0` blocks. Verbose mode also lists the other groups.

A token match can be incidental. Indexed names, WAN and LAN prefixes,
wireless and SDK settings are grouped separately because other code can
build their names dynamically or consume them in binaries. Review the
device startup code, package patches and external consumers before
removing anything. Missing references alone do not prove a key is unused.

### Check BEGIN/END blocks

```sh
python3 tools/ci/check-blocks.py
python3 tools/ci/check-blocks.py --strict
```

The checker reads source files and Makefiles in `router/www` and
`router/others`. It reports missing, crossed and repeated nested markers.
Keep each marker on its own line. GNU sed does not match the end of a
range on the line where it starts.

Warnings identify blocks with no matching deletion range and rules whose
target lacks the block. Removing just the marker lines leaves the contents
in place. Check the target file, including its installed name, before
removing a rule. The checker recognizes the current literal sed ranges,
wildcard loops and installation aliases. It does not evaluate Make
conditionals or prove that a rule runs in every intended profile.

CI fails on structural errors. Use `--strict` to fail on warnings too.
Run the GUI and shell syntax checks after changing filters.

### Check GUI calls against httpd

```sh
python3 tools/ci/check-asp.py
python3 tools/ci/check-asp.py --verbose
```

Compare calls in top-level www templates (.asp, .jsx and .svg) with
the public names in `httpd/tomato.c` (aspapi). For example, `showlog`
dispatches to `asp_showsyslog`. Tags in JavaScript comments still count.
The check also recognizes literal `exec=name` requests to `update.cgi`
and postData assignments on named TomatoRefresh objects in the same
file, including standalone .js files.

The scan combines feature variants before installation and skips literal
`#if 0` blocks. It does not evaluate build profiles, resolve computed
names, verify C implementations or check handler-specific arguments.
Run check-www.js as well to check JavaScript after installation filters.

Unknown names or malformed ASP calls fail CI (exit 1). Missing inputs
or an unreadable registry stop the check (exit 2). Use `--verbose` to
see names without literal GUI references. These may have other callers.

### Check GUI JavaScript

```sh
node tools/ci/check-www.js
```

Use Node.js 22 or newer, GNU Make, GNU sed and standard Linux build tools.
Run only in a trusted checkout. The checker runs the top-level `router/www`
install filters and comment removal on temporary copies. It stops before
minification. The small and full profiles and the extra SDK 7.14 or RT-AC
profile exercise different branches of the Makefile. They are synthetic
configurations, not a complete set of firmware targets.

Node parses the installed JS and JSX files and inline scripts in ASP,
HTML and SVG pages without executing the GUI. A diagnostic such as
`small/basic-network.asp:42` refers to line 42 **after filtering**.
Check the surrounding feature markers in the original file.

ASP calls use placeholders. This check cannot verify generated values,
inline event attributes, browser compatibility or runtime behavior.
Test the affected pages on the router as well.

### Check shell syntax

```sh
python3 tools/ci/check-shell.py
```

Install BusyBox with the ash applet, Bash, GNU sed and GNU coreutils on
the build host. The checker uses Bash for `router/others/rootprep.sh`
and BusyBox ash for the remaining shell scripts in `router/others/`
(including extensionless scripts with a shebang) and `router/rom/rom/etc/profile`.

Run this only in a trusted checkout. It runs the actual `others/Makefile`
install recipe on temporary copies with an empty common.mak. It parses the
scripts with `-n` before and after the install filters. USB, STUBBY, BBT
and IPV6 are toggled independently for ARM or both MIPS CPU generations.
These are syntax test profiles, not firmware build targets.

A failure in an installed script includes the enabled flags and the line
number after filtering. Check the corresponding conditional blocks in the
source. Host BusyBox can differ from the firmware build. Test runtime
behavior on the router as well.

### Find unknown router symbols

```sh
python3 tools/ci/check-symbol-usage.py
python3 tools/ci/check-symbol-usage.py --strict
```

Compare literal `TCONFIG_*` names in preprocessor conditions and Make
references with `router/config/config.in`. The scan covers the top-level
Makefile and common.mak, router Makefile, patches/series.mk, rc, httpd,
shared, www, mdu, openvpn_plugin_auth_nvram, others, rom, rstats, cstats,
mssl, nvram, nvram_arm, taskset and wanuptime where present. In others
and rom it also looks for `$TCONFIG_*` and `${TCONFIG_*}` references in
.sh files, profile and scripts with a shebang. In package patches it
checks added lines only. Locations refer to the patch file itself.

Local runs report unknown names by default. FreshTomato checks uses
`--strict` and fails on unknown names. The report remains available in the
job summary even when the check fails. Check suggested spellings against
the intended feature before editing. A symbol supplied by another build
file may be intentional. This text scan cannot resolve generated names,
evaluate conditional branches or detect every reference in a macro.

### Check local GUI links

```sh
python3 tools/ci/check-www-links.py
python3 tools/ci/check-www-links.py --strict
```

Look for missing local pages, scripts, stylesheets and images in top-level
GUI files. The check reads literal attributes, `_nextpage` fields, CSS
`url()` references and the navigation menu in `tomato.js`. It recognizes
the `index.asp` alias and literal install renames in `www/Makefile`.

CI runs with `--strict` and fails on unresolved links. Omit `--strict` for
a local report. Missing inputs fail in both modes. Before changing a link,
check whether the target is generated or served by httpd and whether the
field is still used. This source-level check skips external URLs, nested
paths and computed filenames. It does not evaluate feature guards or
verify which files are present in a particular firmware image.

### Check GUI service commands

```sh
python3 tools/ci/check-services.py
python3 tools/ci/check-services.py --verbose
```

Compare literal `_service` commands in top-level GUI files with `svc_table`
in `rc/services.h` and the actions in `rc/services.c`. An unknown service
or action fails the check. For example, `dnsmasq-restat` should be
`dnsmasq-restart`. Empty fields and the global restart marker `*` are valid.

The check recognizes single-line inputs, assignments, simple ternaries,
object fields and literal query parameters. Use `--verbose` to locate
skipped assignments. Review computed names and multiline expressions by
hand. The check considers all feature guards together and checks numeric
suffixes against their minimum only. It does not validate modifiers,
build-specific limits or the final string assembled at runtime.

### Check patch selection rules

```sh
python3 tools/ci/check-patch-policy.py
```

Run this after renaming or deleting patches or editing `router/patches/series.mk`.
Only the patch catalogue and its Make rules are needed. The checker uses GNU
Make to expand the rules for ARM and MIPS with IPv6 and KEYGEN on and off.
It reports unmatched or repeated rules, conflicting platform assignments
and unexpected differences between declared rules and selected files.

GitHub Actions runs this check before applying patches. Both platform
selections use the current checkout's catalogue. Run the package tests
separately to verify that the patches apply to the actual sources.

### Add a package patch

1. Place an ordinary unified diff in `router/patches/<package>/`. Use paths
   relative to `router/`, e.g. `dnsmasq/src/option.c` for `patch -p0`.
2. Pick a numbered filename that puts the patch after its dependencies.
   New patches are shared by default. Check `router/patches/series.mk` for
   platform and feature rules.
3. Run the package check in each affected checkout. It tests the selected
   series in build order, reverses it in reverse order, then applies it again.
   It compares the restored and reapplied trees with their earlier snapshots.

| Result | What to do |
| --- | --- |
| `OK` | Build and test the affected firmware variants. |
| `offset` | The context matched at a different line. Refresh the patch, even if the warning appeared only during reverse. |
| `fuzz` or failed hunk | Inspect the changed context and patch order. Try the previous source revision as a base. |
| `inactive on this platform` | The series was skipped. Check it in a checkout where it is active. |

### Check all packages

```sh
python3 tools/ci/check-patches.py all
```

`--all` is an alias. Use either form on its own. The checker scans the
immediate subdirectories of `router/patches/` in alphabetical order, including
new, uncommitted patches. Leftover `.patch.tmp` files trigger an error.

Run this in each checkout to cover both platforms. The usual `series.mk`
rules and feature variants still apply. The summary counts packages once,
even when several variants run. Inactive packages are counted separately.

The scan continues after a package fails and lists failed names at the end.
It exits with a nonzero status if any package failed or no series were found.
To retry just the failures, pass their names instead of `all`.

### Run a full check on GitHub

Open **Actions → FreshTomato package patches → Run workflow**. Choose the
branch and leave `package` set to `all`, or enter one directory name such as
`dnsmasq`. Run each repository separately. The full scan downloads sources
for all package directories and may take longer than a regular push check.

From the checkout for the repository you want to test, you can also use
the GitHub CLI. Replace `mips-master` with the branch you want to check.

```sh
gh workflow run patches.yml --ref mips-master -f package=all
```

The full run summary lists package counts, failed names and the number of
offset warnings. One hunk can warn in multiple phases. Check the log for
details. Warnings alone do not fail the job. Push and pull request runs
continue to use the existing change-based selection.

## Refresh patches after a source update

Save the old revision **before** replacing the package sources. Run the
following steps in the same shell.

```sh
old=$(git rev-parse HEAD)
```

Import the new upstream sources without applying any patches. Keep the existing
patch files unchanged. Preview the changes first.

```sh
python3 tools/refresh-patches.py dnsmasq --base "$old"
```

With a base revision, the tool can repair small changes to outer context lines.
It checks the result against a three-way merge for each affected file. Without
`--base`, it requires exact context. If a match is ambiguous or a merge fails,
inspect the reported hunk before continuing.

Once the preview looks right, write the updated patch files and review them.

```sh
python3 tools/refresh-patches.py dnsmasq --base "$old" --write
git diff -- 'release/*/router/patches/dnsmasq/*.patch'
python3 tools/ci/check-patches.py dnsmasq
```

`--write` requires a clean package patch directory. It leaves the package
sources and Git index alone. Commit the patch updates separately from the
source import if you plan to transfer them to the other repository.

## Transfer a patch commit from MIPS to ARM

Start in the MIPS checkout. Update the target sources first. The selected
commit must have one parent and change only `.patch` files for one package.
Replace `HEAD` with a commit ID if needed.

```sh
target=../freshtomato-arm
mail=$(mktemp)
python3 tools/port-patches.py "$target" HEAD > "$mail"
```

The exporter checks the commit against the target and tests its active series
on a temporary copy. It writes a Git mailbox to standard output. **Only after
a successful export**, review and apply it in the same shell.

```sh
git apply --stat "$mail"
git -C "$target" am --directory=release/src-rt-6.x.4708/router "$mail"
```

For ARM to MIPS, set `target=../freshtomato-mips` and use
`--directory=release/src/router`. Avoid `--whitespace=fix` when importing
patch files. Spaces in their context lines can be significant.

## CodeQL for workflows and tools

The CodeQL workflow uses advanced setup. Leave default setup disabled.
Separate jobs analyze Actions, Python and JavaScript/TypeScript in a sparse
checkout of `.github/workflows`, `.github/actions` and `tools`. This does
not cover firmware C sources, router pages or third-party packages.

Pushes to arm-master, mips-master and mips-RT-AC and pull requests trigger
analysis for changes under those GitHub directories or to Python (.py)
and JavaScript (.js) files under tools. The weekly run uses the default
branch. Run manually from the repository root with GitHub CLI:

```sh
gh workflow run codeql.yml
gh run list --workflow codeql.yml --limit 5
```

Check all three jobs in Actions and review code scanning alerts in the
repository security tab. A successful job can still produce alerts.

### Router CodeQL

The separate Router CodeQL workflow checks top-level C sources and headers
in rc, httpd, shared, mdu, rstats, cstats, mssl, nvram, nvram_arm, taskset,
wanuptime and openvpn_plugin_auth_nvram where present. The JavaScript job
takes standalone www/*.js files except html5-qrcode.js, md5.js, qrcode.js,
termlib_min.js and wireguard.js. Keep event filters and sparse checkout
patterns in sync. Each job has a distinct router analysis category.

Run `gh workflow run codeql-router.yml` for a manual check. Relevant pushes
and pull requests also trigger the workflow, as does a weekly schedule.
The summary counts input files on disk. Check CodeQL diagnostics for actual
extraction coverage. Without a firmware build, missing SDK headers, generated
files and feature defines can affect C analysis. Keep target builds and
check-www.js for filtered pages and ASP/JSX templates.
