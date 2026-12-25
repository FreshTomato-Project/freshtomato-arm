# Contributing to FreshTomato

Whether you're fixing a typo, tracking down a long-standing bug or bringing
FreshTomato to another router, you're welcome here.

You don't need to own every supported device, understand every Broadcom SDK
or have a museum of MIPS routers in your basement. We've got that last part
covered.

**Found a possible security vulnerability?** Please follow [SECURITY.md](SECURITY.md)
and report it privately before opening a public issue or pull request.

A useful pull request lets another developer reproduce the problem, understand
the fix and decide which routers need testing. For a small correction, a few
sentences are enough.

## Choose a branch

| Repository | Base branch | Targets |
|---|---|---|
| freshtomato-arm | `arm-master` | ARM SDK 6, 7 and 7.14 |
| freshtomato-mips | `mips-master` | MIPS RT |
| freshtomato-mips | `mips-RT-AC` | MIPS RT-N and RT-AC |

If the change affects shared code, identify the other affected branches and
link any companion PRs. Mention which trees you could check. You can submit
a useful fix even if you only own one affected router.

For a new feature, a large refactor or a change to saved settings, discuss
the intended behaviour and compatibility impact before investing in a large
implementation. For a bug fix, include a reproducer and the affected release
or commit. Link the issue if one exists.

## Prepare the change

- Read [Developing FreshTomato](DEVELOPING.md) for the relevant build and test
  paths. See the [README](README.md) for toolchain setup and image targets.
- Keep one logical change per commit. Keep a fix and its regression test
  together. Separate unrelated cleanup, package upgrades and formatting.
- Write the subject in English, starting with the component. Explain the
  cause, the effect on users and why the change works in the commit body.
- If sending patch files, use `git format-patch` with at least three lines of
  context wherever available. A GitHub PR does not need duplicate patch files.
- Review the full diff against the target branch. Remove build products,
  local configuration and unrelated changes. Run `git diff --check` against
  the same base.

Example commit message

```text
rc: remove WireGuard policy rules using the active configuration

Saving a new routing policy before stopping the tunnel can leave the
previous rules installed. Record the cleanup commands at startup so
that stopping the tunnel removes the rules created by that instance.
```

## Things that make our lives harder

- Mixing a bug fix with a new feature and a weekend's worth of cleanup.
- Reformatting an entire file to change three lines.
- Adding a dependency that takes more flash than the feature itself.
- Removing code because your particular build never uses it.
- Assuming MIPS is dead. We have convincing evidence to the contrary.
- Sending a major redesign before discussing it with the maintainers.

## AI-assisted contributions

AI-assisted development is welcome. You're responsible for understanding,
reviewing and testing the code you submit. Be ready to explain why it works,
describe what you verified and address review comments.

Large, unreviewed AI-generated changes are unlikely to be accepted.

## Credit and provenance

Submit work you have the right to contribute under the applicable licence.
Keep existing attribution, copyright notices and licence terms. For a port
or backport, link the original commit, identify its author and explain local
adaptations. Preserve existing trailers. Do not add a sign-off on someone
else's behalf.

For new device support, identify the hardware revision and the source of
board data, drivers and firmware files. Flag any uncertainty about
redistribution before including third-party material.

## Report what you tested

Give the target, image profile, hardware revision and relevant options.
Separate compilation from boot and functional tests. Describe the observed
result and any remaining gaps. For example, a successful ARM AIO build
leaves the MIPS and feature-disabled paths unverified.

Redact credentials, tokens, private keys, device identifiers and personal
data from logs and screenshots. Avoid posting complete NVRAM dumps or
configuration backups.
