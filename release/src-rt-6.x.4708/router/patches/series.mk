# Shared series policy. New patches are common unless listed below.
# Paths are relative to router/patches. A trailing % covers a whole package.
# Architecture qualifiers on colliding filenames are permanent, never renamed.

patch_arm_only := \
	diskdev_cmds-332.25/% \
	dropbear/101-tomato-specific.arm.patch \
	e2fsprogs/110-default-metadata-csum-for-ext4.patch \
	e2fsprogs/115-configure-make-libmagic-optional-and-configurable.patch \
	ebtables/104-do-not-build-ipv6-extension.arm.patch \
	glib2/% \
	iperf/101-tomato-features.patch \
	iproute2-3.x/% \
	ipset/% \
	iptables-1.8.x/% \
	irqbalance/% \
	libusb10/101-fix-build-break.arm.patch \
	openvpn/% \
	pcre2/% \
	php/% \
	pptpd/105-use-real-size-optimizations.arm.patch \
	samba3/010-patch-cve-2015-5252.patch \
	samba3/011-patch-cve-2015-5296.patch \
	samba3/012-patch-cve-2015-5299.patch \
	samba3/015-patch-cve-2015-7560.patch \
	samba3/028-CVE-2016-2125-v3.6.patch \
	samba3/031-CVE-2017-12163-v3.6.patch \
	samba3/032-CVE-2017-12150-v3.6.patch \
	samba3/032-CVE-2018-1050-v3-6.patch \
	samba3/310-remove_error_strings.patch \
	samba3/320-debug_level_checks.patch \
	samba3/331-disable-wbint-print-arm.patch \
	transmission-4/% \
	wireguard-tools/% \
	xl2tpd/101-tomato-specific.arm.patch \
	xl2tpd/200-fix-build-break.arm.patch \
	zfs/%

patch_mips_only := \
	dnsmasq/112-add-back-ability-to-compile-without-IPv6-support.patch \
	dnsmasq/120-reduce-size.patch \
	dnsmasq/130-suppress-unwanted-errors-in-log.patch \
	dropbear/101-tomato-specific.mips.patch \
	dropbear/140-supress-build-warnings.patch \
	e2fsprogs/114-CVE-2022-1304-libext2fs-add-sanity-check-to-extent-manipulation.patch \
	ebtables/103-build-only-needed-extensions.patch \
	ebtables/104-do-not-build-ipv6-extension.mips.patch \
	ebtables/105-reduce-size.patch \
	glib/% \
	igmpproxy/% \
	iperf/101-tomato-features-patch.patch \
	iproute2/% \
	ipset-6.24/% \
	iptables/% \
	libjson-c/200-json-c-gcc42-json-pointer-typedef.patch \
	libubox/106-fix-build-break-on-mips.patch \
	libusb10/101-fix-build-break.mips.patch \
	nfs-utils/% \
	ntfs-3g/102-reduce-size.patch \
	openssl-3.5/151-trim-cli.patch \
	openvpn-2.5/% \
	pptpd/105-use-real-size-optimizations.mips.patch \
	samba3/031-mips-partial-write-checks.patch \
	samba3/410-mips-build.patch \
	samba3/420-mips-preserve-username-case.patch \
	samba3/430-mips-client-session-fallback.patch \
	samba3/440-mips-generated-dcerpc.patch \
	samba3/450-mips-generated-annotations.patch \
	samba3/490-mips-legacy-wrapper.patch \
	samba3/495-mips-legacy-text.patch \
	snmp/110-reduce-size.patch \
	wsdd2/102-fix-build-break.patch \
	xl2tpd/101-tomato-specific.mips.patch \
	xl2tpd/102-reduce-size.patch \
	xl2tpd/200-fix-build-break.mips.patch

# Keep the platform decision independent of the current feature flags.
ifeq ($(TCONFIG_BCMARM),y)
patch_exclude := $(patch_mips_only)
else
patch_exclude := $(patch_arm_only)
endif

# Package name -> ordered list of platform patches, relative to router/.
platform_patches = $(filter-out $(addprefix patches/,$(patch_exclude)),$(sort $(wildcard patches/$(1)/*.patch)))

# Feature-specific patches are optional at apply time. During cleanup the
# reverse dry run checks what is actually present, even after options change.
patch_disabled :=
ifeq ($(TCONFIG_IPV6),y)
patch_disabled += patches/ebtables/104-do-not-build-ipv6-extension.%.patch
endif
ifneq ($(TCONFIG_BCMARM),y)
ifeq ($(TCONFIG_KEYGEN),y)
patch_disabled += patches/openssl/102-tomato-mips-specific.patch
patch_disabled += patches/openssl-1.1/104-reduce-size-for-smaller-targets.patch
endif
endif

# Package name -> selected forward series for both the build and CI.
selected_patches = $(filter-out $(patch_disabled),$(call platform_patches,$(1)))

# Quote each path before passing the list to a shell.
patch_args = $(foreach p,$(1),'$(subst ','"'"',$(p))')

ifeq ($(firstword $(MAKEFILE_LIST)),patches/series.mk)
.PHONY: print-series
print-series:
	@printf '%s\n' $(call patch_args,$(call selected_patches,$(PACKAGE)))
endif
