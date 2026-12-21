# Router build and userspace

Read the root instructions and the relevant component instructions. These rules also cover changes that cross component boundaries.

## Trace the build

- Trace the selected image recipe through configuration, package dependencies, compilation, installation and cleanup. Distinguish host tools from binaries executed on the router.
- Check where a make variable becomes a C preprocessor symbol or a web build rule. Confirm how the disabled state is represented before choosing a test.
- Consult `PLATFORM-SYMBOLS.md` before changing build symbols. Document each affected symbol's purpose, definition, build stage, target coverage and dependencies. Distinguish raw Make variables, CONFIG_* and TCONFIG_* even when they currently select the same targets.
- Preserve existing BEGIN and END markers and their matching Makefile rules, especially in www and others. Check the installed output after filtering.
- Edit the tracked source behind generated files or symlinks. Check incremental rebuilds when changing stamps, dependencies or patch selection.
- Keep development files out of the firmware. Inspect wildcard install rules when adding files.

## Optional features

- Keep shared behaviour independent of optional tools. Guard feature-specific includes, declarations, code, initialisation, cleanup, GUI elements and installed assets consistently.
- Keep common logic outside guards. Avoid copying entire functions for small platform differences.
- Use project limits such as MWAN_MAX. Check reduced NVRAM and size-optimised variants where relevant.
- Exercise enabled and disabled builds and meaningful combinations of independent features. Inspect both for missing symbols, new warnings and unwanted dependencies.
- For settings changes, trace the GUI field, httpd validation, NVRAM representation, service notification and runtime consumer. Preserve saved configurations and defaults.
