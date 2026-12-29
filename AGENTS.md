# FreshTomato Development Instructions

## Scope

- Apply these rules to FreshTomato code. Follow more specific instructions in the directories containing the files you change. When working from the root, read the applicable child files explicitly.
- Follow explicit developer instructions within the authorised scope. Preserve upstream conventions in imported packages, vendor SDKs and the kernel.
- Prioritise correctness, security and connectivity, then compatibility and maintainability. Measure resource costs before trading clarity for size.

## Engineering philosophy

- FreshTomato is embedded Linux router firmware, not a general-purpose desktop or server application.
- Prioritise reliability, simplicity, maintainability, performance and firmware size.
- Every additional dependency, abstraction and feature must justify its resource cost.
- Do not introduce complexity to accommodate purely hypothetical future requirements.
- Prefer established project conventions over personal coding preferences.

## Firmware size and resource efficiency

- Always consider the impact of changes on the final compiled firmware.
- FreshTomato uses a compressed SquashFS filesystem. Consider both uncompressed binary size and compressed firmware size.
- Consider flash storage, runtime RAM, CPU utilisation and execution overhead.
- Reuse existing functions, libraries and utilities wherever practical.
- Avoid introducing new libraries or external binaries when existing components can achieve the same result.
- Avoid unnecessary string duplication, lookup tables, buffers and persistent allocations.
- Prefer compile-time decisions over runtime complexity when appropriate.
- Consider conditional compilation for hardware-specific or optional functionality.
- Preserve existing build-time feature selection mechanisms.
- Do not sacrifice reliability or security for marginal size reductions.
- Quantify size improvements using actual build measurements whenever possible. Never invent estimated savings.

## Coding style

- Inspect neighbouring code before making modifications.
- Preserve existing indentation, whitespace, naming conventions and brace placement.
- Follow the established coding style of each individual component.
- Keep changes focused and minimal.
- Prefer straightforward code over clever or unnecessarily compact implementations.
- Avoid unnecessary wrapper functions, abstraction layers and design patterns.
- Do not reformat unrelated code.
- Keep comments concise and meaningful.
- Comments should explain why something is done when the implementation itself already explains how.
- Use tabs for indentation where consistent with neighbouring code.
- In C, HTML, ASP and JavaScript, wrap for line length only above 200 columns. Keep existing logical breaks and split long expressions at natural boundaries. Never change rendered whitespace or string contents just to wrap a line.
- Write comments in English and wrap prose at about 80 columns. Preserve machine-readable markers.
- Document every new function, including local helpers, immediately above its definition. Briefly describe its purpose, arguments and return value or exit status. Mention output parameters, ownership, side effects and error cases where relevant. One line is enough for simple functions.
- Keep documentation current when changing a function's contract.

## Existing and apparently unused code

- Never automatically remove apparently unused or unreferenced functions, variables, macros, files or configuration options.
- Report such findings to the developer as potential cleanup opportunities.
- Provide the file path, line number, symbol name and supporting evidence.
- Consider references through conditional compilation, macros, function pointers, callbacks, generated code, scripts and alternative firmware builds.
- Remember that a symbol unused in one build configuration may be required in another.
- Obtain explicit approval before deleting apparently unused code outside the requested change. Replacing code as part of an authorised fix or refactoring is permitted.
- Keep unrelated cleanup separate from the requested modification.

## Embedded Linux and BusyBox compatibility

- Target BusyBox ash on the router. Build-host scripts follow their own interpreter and tool requirements. Quote expansions and propagate meaningful failures.
- Do not assume GNU desktop utilities are available.
- Verify which BusyBox commands and options are supported by the project's actual BusyBox version and configuration.
- Prefer POSIX-compatible shell syntax unless the target environment explicitly supports additional features.
- Do not introduce Bash-specific syntax into BusyBox ash scripts.
- Avoid unnecessary subprocesses, pipelines and external command invocations.
- Prefer shell built-ins where practical.
- Reuse existing firmware utilities and internal interfaces.
- Consider command execution overhead, particularly in frequently executed scripts.
- Verify the availability of kernel features, modules and interfaces before relying on them.
- Do not assume that capabilities available on the compilation server are available on the target router.

## New source file headers

- Follow the header templates in DEVELOPING.md for new FreshTomato userspace .c files and complete .asp pages. Use the actual filename, purpose, copyright holder, year and project URL. Author credit is optional.
- Start C files with a block comment including the applicable license notice. For ASP pages, follow router/www/AGENTS.md and describe what users can do on the page.
- Preserve existing credits and license terms. Exclude generated, third-party, SDK and kernel files. Avoid unrelated header changes.

## C programming

- Use ANSI C89/C90 syntax in FreshTomato userspace C on ARM and MIPS. Keep the existing compiler mode and target APIs.
- Declare local variables at the start of the function before statements. Avoid declarations in for initialisers, mixed declarations and code, variable-length arrays and C++ style comments. Use /* ... */.
- Prefer strlcpy(), strlcat() and snprintf() where available. Pass the destination capacity, check consequential truncation and distinguish arrays from pointers when using sizeof.
- Reuse existing helpers and named limits. Prefer direct C processing over repeated shell pipelines in frequent operations.
- Avoid unnecessary dynamic memory allocation.
- Check allocation failures and release resources correctly.
- Avoid oversized stack allocations, especially in embedded components.
- Validate buffer sizes, string operations and numeric conversions.
- Check return values where failures can affect correctness.
- Avoid undefined behaviour, integer overflow and unsafe pointer operations.
- Use static linkage for internal functions where appropriate and consistent with project conventions.
- Avoid introducing unnecessary globally visible symbols.
- Evaluate compiler warnings rather than suppressing them indiscriminately.
- Do not change global compiler or linker optimisation flags without explicit approval.

## NVRAM and persistent storage

- Reuse existing NVRAM variables where their semantics are appropriate.
- Do not introduce new NVRAM variables unnecessarily.
- Consider NVRAM capacity limitations.
- Minimise persistent writes and unnecessary commits.
- Consider flash wear when implementing persistent functionality.
- Preserve existing configuration compatibility across firmware upgrades.
- Handle missing, empty, invalid and legacy configuration values gracefully.
- Do not silently change existing defaults or configuration semantics.
- Do not write temporary data to persistent storage without a compelling reason.
- Respect debug_nocommit where applicable. Avoid committing unchanged values. Account for concurrent saves and background updates.

## Hardware and build compatibility

- Do not assume all routers have identical CPU architectures, RAM, flash capacity, drivers or kernel capabilities.
- Consider the limitations of older and lower-specification devices.
- Inspect existing hardware-specific conditional compilation and feature guards.
- Preserve compatibility with supported toolchains and cross-compilation environments.
- Remember that successful compilation on the Linux development host does not establish compatibility with the target router.
- Consider endianness, alignment and integer width when relevant.
- Avoid introducing architecture-specific optimisations without appropriate guards and justification.
- Do not modify generated files when the appropriate change belongs in their source or build rules.
- When adding, renaming, removing or changing the meaning or availability of a platform or build symbol (including TCONFIG_*), update the affected tree's `router/PLATFORM-SYMBOLS.md` in the same commit, even for changes outside `router/`.
- Compare the corresponding ARM and MIPS paths when available. Share logic where possible and keep SDK, driver and toolchain differences explicit. Report relevant divergence without silently expanding the requested scope.

## Security

- Treat externally supplied data as untrusted.
- Validate web interface parameters, shell arguments, configuration values and network input.
- Prevent command injection, path traversal, buffer overflows and unintended privilege escalation.
- Avoid unsafe construction of shell commands.
- Do not expose credentials, authentication tokens or sensitive configuration in logs.
- Preserve authentication and authorisation checks.
- Do not weaken security mechanisms to simplify implementation.
- Consider that router services may be exposed to untrusted networks.
- Report security weaknesses discovered during unrelated work, but do not silently expand the requested scope.

## Testing and validation

- Inspect the relevant build system before proposing build commands.
- Use the correct target toolchain and firmware configuration.
- Prefer focused compilation and validation before launching expensive full firmware builds.
- Ask before initiating lengthy or resource-intensive full builds unless explicitly requested.
- Consider normal operation, boundary conditions and failure scenarios.
- Consider configuration upgrades and backwards compatibility.
- Verify that conditional compilation remains valid for affected configurations.
- When measuring firmware size, compare equivalent builds using the same toolchain, configuration and compression settings.
- Never claim that code has compiled, passed tests or worked on hardware unless this was actually verified.
- Clearly state which tests were performed and which remain outstanding.

## Git and repository safety

- Identify the current Git branch before modifying code.
- Inspect the working tree and existing changes.
- Treat existing uncommitted changes as intentional developer work.
- Never overwrite, discard, revert or stash developer changes without permission.
- Never commit, push, force-push, merge, rebase or switch branches in the developer’s repository without explicit permission. Temporary commits in an isolated copy are allowed for requested patch generation.
- Do not modify Git configuration or ignore rules without approval.
- Avoid mixing unrelated modifications in a single change.
- Inspect the final diff before reporting completion.
- Do not accidentally include generated binaries, temporary files or build artefacts in changes.

## Patch delivery

- When a patch is requested, use git format-patch against the supplied revision. Follow local subject conventions and explain the cause, final change and relevant compatibility decisions in English.
- Keep independent changes separate unless the developer requests a single commit. Preserve modes and line endings.
- Include at least three unchanged lines on each side of a hunk where available. Check the diff for whitespace errors and unrelated changes.
- Test forward application on the intended base and reverse application on the patched tree. Identify the exact base and any checks that could not be run.

## Development workflow

- Understand the existing implementation before proposing changes.
- Trace the relevant execution path rather than relying on filenames or assumptions.
- Search for existing implementations before writing new functionality.
- For straightforward tasks, proceed with focused changes.
- For unrequested architectural changes or significant side effects outside the authorised scope, explain the proposed approach and obtain approval first.
- If multiple approaches are available, prefer the simplest reliable solution with the lowest reasonable resource cost.
- Avoid repeatedly scanning the entire repository when targeted searches are sufficient.
- Use Git-aware searches or targeted ripgrep searches where appropriate.
- Avoid unnecessary indexing of build output, toolchains, generated files and third-party source trees.
- Do not make unrelated modifications merely because an opportunity was discovered.

## Communication and reporting

- Be concise, technically precise and direct.
- Distinguish verified facts from assumptions.
- Challenge technically incorrect assumptions when necessary.
- Explain material trade-offs rather than simply agreeing with the developer.
- Provide complete, directly executable commands when requesting terminal operations.
- Do not require the developer to assemble fragmented commands unnecessarily.
- Identify potentially destructive operations before executing them.
- Report blockers, incomplete work and unverified assumptions explicitly.
- Do not conceal errors or failed tests.
- Keep routine reports brief. For substantial changes, cover the relevant items below.
  1. What changed and why.
  2. Files and relevant functions modified.
  3. Measured size changes or clearly qualified resource impact, if relevant.
  4. Tests and compilation checks actually performed.
  5. Remaining risks or limitations.
  6. Optional code quality or size optimisation opportunities requiring approval.

## Fundamental principle

Produce the smallest, simplest and most reliable implementation that correctly solves the problem.

FreshTomato is firmware. Every unnecessary byte, process, dependency, allocation and persistent write deserves scrutiny, but never at the expense of correctness, security or maintainability.
