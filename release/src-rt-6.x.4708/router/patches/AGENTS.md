# Package patch series

- Inspect the package version, source layout, existing series and recipe before editing. Check feature-dependent renames and exclusions.
- Follow local numbering and naming. Include applicable CVE identifiers for security backports and record the upstream revision and adaptation in the patch or commit description.
- Prefer minimal upstream fixes. Check prerequisites, equivalent existing fixes and differences in older APIs.
- Generate each inner patch against the state after all preceding patches. Match the recipe's path stripping. Keep at least three context lines on each side where available.
- Distinguish the outer Git commit from patches consumed by the package build. Validate both layers.

## Round trip

- In a disposable source copy, record the initial state and apply the complete selected series using the recipe's order and options. Check each dry run and actual application individually.
- Inspect patch_files and unpatch_files in the parent Makefile. A failed dry run may silently skip a patch. A successful make exit alone does not establish that every patch ran.
- Check for rejects, fuzz, offsets and skipped hunks. Reverse the series in recipe order and compare contents and file presence with the original snapshot.
- Repeat application without a full clean. For security fixes, include a focused regression check when feasible. Report configurations and any missing verification.
