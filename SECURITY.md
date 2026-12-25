# FreshTomato security policy

## Report a vulnerability privately

If you suspect a security issue in FreshTomato, please contact us privately
before opening a public issue or pull request, posting on a forum or sharing
technical details elsewhere.

Choose one reporting channel. A single report is enough even if both
architectures are affected.

- [Report a vulnerability in FreshTomato ARM](https://github.com/FreshTomato-Project/freshtomato-arm/security/advisories/new)
- [Report a vulnerability in FreshTomato MIPS](https://github.com/FreshTomato-Project/freshtomato-mips/security/advisories/new)
- Email [security@freshtomato.org](mailto:security@freshtomato.org) if you prefer to report by email or do not have a GitHub account.

### What to include

Start with what happened, who could trigger it and what they could gain or
disrupt. Include as much of the following as you know.

- Router model, hardware revision, firmware version and exact image filename.
  For custom builds, include the branch, commit and relevant build options.
- Affected service, configuration and any changes from the defaults.
- Required access, including LAN or WAN reachability, authentication,
  privileges and any action required from another user.
- Steps to reproduce, expected behaviour and observed impact. A minimal
  example or a short log excerpt can help if it is safe to share.
- Related CVEs, upstream fixes or suggested changes, if available.

Please redact passwords, keys, tokens and personal data. Do not send full
NVRAM dumps or configuration backups, even in a private report.

## What we investigate

Examples include authentication bypass, command injection, cross-site
scripting, cross-site request forgery, exposure of private data, network
denial of service and traffic escaping firewall or VPN policy.

FreshTomato administrators can intentionally run commands as root. That
capability alone is expected. If an untrusted website can make a logged-in
administrator's browser run a command without their consent, please report
it. The distinction is who controls the action and whose privileges it uses.

### Third-party components and CVEs

FreshTomato sometimes backports fixes while retaining the upstream version
number. A scanner's version match is a useful lead. When assessing exposure,
we also check existing patches, build options and whether the affected code
can run on the reported device.

If you suspect a missing fix, send the CVE identifier and affected image
even if you cannot reproduce the issue or verify the backport yourself.

## Supported versions

We investigate reports against the latest stable release and current ARM
and MIPS development branches. We generally develop fixes on the affected
branches and ship them in a subsequent firmware release. A separate update
to the current stable release is not guaranteed.

Older releases generally receive no further updates. We review reports
about unofficial or modified builds on a best-effort basis. Please mention
whether you have also observed the issue on an official image, if known.

Legacy kernels, proprietary drivers and hardware limits can affect which
fixes are practical on a particular router.

## Coordinated disclosure

We aim to acknowledge reports, investigate the affected configurations and
coordinate publication with the reporter. Please give us a reasonable
opportunity to investigate and prepare a fix before publishing details.
If you have a disclosure date in mind, include it in your report.

FreshTomato is maintained by volunteers. Response and resolution times vary
with the issue, access to hardware and upstream dependencies. We will only
credit you publicly with your consent. FreshTomato does not currently offer
a paid bug bounty programme.

Test only devices and networks you own or have explicit permission to test.
Avoid disrupting other users or accessing their data.

Thank you for helping keep FreshTomato users safe.
