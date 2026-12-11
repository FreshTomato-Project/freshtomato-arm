/*
 * Linux network interface code
 *
 * Copyright 2005, Broadcom Corporation
 * All Rights Reserved.
 * 
 * THIS SOFTWARE IS OFFERED "AS IS", AND BROADCOM GRANTS NO WARRANTIES OF ANY
 * KIND, EXPRESS OR IMPLIED, BY STATUTE, COMMUNICATION OR OTHERWISE. BROADCOM
 * SPECIFICALLY DISCLAIMS ANY IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A SPECIFIC PURPOSE OR NONINFRINGEMENT CONCERNING THIS SOFTWARE.
 *
 * $Id: interface.c,v 1.13 2005/03/07 08:35:32 kanki Exp $
 *
 * Fixes/updates (C) 2018 - 2026 pedro
 * https://freshtomato.org/
 *
 */


#include "rc.h"

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <error.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/socket.h>
#ifdef TCONFIG_BCMARM
#include <linux/if_vlan.h>
#include <linux/sockios.h>
#endif
#include <net/route.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if_arp.h>
#include <proto/ethernet.h>

#include <shutils.h>
#include <bcmnvram.h>
#include <bcmutils.h>
#include <bcmparams.h>
#include <bcmdevs.h>
#include <shared.h>

/* needed by logmsg() */
#define LOGMSG_DISABLE	DISABLE_SYSLOG_OS
#define LOGMSG_NVDEBUG	"interface_debug"


int _ifconfig(const char *name, int flags, const char *addr, const char *netmask, const char *dstaddr, int mtu)
{
	int s;
	struct ifreq ifr;
	struct in_addr in_addr, in_netmask, in_broadaddr;

	logmsg(LOG_DEBUG, "*** %s: name=[%s] flags=[%04x] %s addr=[%s] netmask=[%s] mtu=[%d]", __FUNCTION__, name ? : "", flags, (flags & IFUP) ? "IFUP" : "", addr ? : "", netmask ? : "", mtu ? : 0);

	if (!name)
		return -1;

	/* open a raw socket to the kernel */
	if ((s = socket(AF_INET, SOCK_RAW, IPPROTO_RAW)) < 0)
		return errno;

	/* set interface name */
	strlcpy(ifr.ifr_name, name, IFNAMSIZ);
	
	/* set interface flags */
	ifr.ifr_flags = flags;
	if (ioctl(s, SIOCSIFFLAGS, &ifr) < 0) {
		logerr(__FUNCTION__, __LINE__, name);
		goto error;
	}
	
	/* set IP address */
	if (addr) {
		inet_aton(addr, &in_addr);
		sin_addr(&ifr.ifr_addr).s_addr = in_addr.s_addr;
		ifr.ifr_addr.sa_family = AF_INET;
		if (ioctl(s, SIOCSIFADDR, &ifr) < 0) {
			logerr(__FUNCTION__, __LINE__, name);
			goto error;
		}
	}

	/* set IP netmask and broadcast */
	if (addr && netmask) {
		inet_aton(netmask, &in_netmask);
		sin_addr(&ifr.ifr_netmask).s_addr = in_netmask.s_addr;
		ifr.ifr_netmask.sa_family = AF_INET;
		if (ioctl(s, SIOCSIFNETMASK, &ifr) < 0) {
			logerr(__FUNCTION__, __LINE__, name);
			goto error;
		}

		in_broadaddr.s_addr = (in_addr.s_addr & in_netmask.s_addr) | ~in_netmask.s_addr;
		sin_addr(&ifr.ifr_broadaddr).s_addr = in_broadaddr.s_addr;
		ifr.ifr_broadaddr.sa_family = AF_INET;
		if (ioctl(s, SIOCSIFBRDADDR, &ifr) < 0) {
			logerr(__FUNCTION__, __LINE__, name);
			goto error;
		}
	}

	/* set dst or P-t-P IP address */
	if (dstaddr && *dstaddr) {
		inet_aton(dstaddr, &in_addr);
		sin_addr(&ifr.ifr_dstaddr).s_addr = in_addr.s_addr;
		ifr.ifr_dstaddr.sa_family = AF_INET;
		if (ioctl(s, SIOCSIFDSTADDR, &ifr) < 0) {
			logerr(__FUNCTION__, __LINE__, name);
			goto error;
		}
	}

	/* set MTU */
	if (mtu > 0) {
		ifr.ifr_mtu = mtu;
		if (ioctl(s, SIOCSIFMTU, &ifr) < 0) {
			logerr(__FUNCTION__, __LINE__, name);
			goto error;
		}
	}

	close(s);
	return 0;

error:
	close(s);

	return errno;
}

static int route_manip(int cmd, char *name, int metric, char *dst, char *gateway, char *genmask)
{
	int s, err = 0;
	struct rtentry rt;

	logmsg(LOG_DEBUG, "*** %s: cmd=[%s] name=[%s] addr=[%s] netmask=[%s] gateway=[%s] metric=[%d]", __FUNCTION__, cmd == SIOCADDRT ? "ADD" : "DEL", name ? : "", dst ? : "", genmask ? : "", gateway ? : "", metric ? : 0);

	/* open a raw socket to the kernel */
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		return errno;

	/* fill in rtentry */
	memset(&rt, 0, sizeof(rt));
	if (dst && *dst)
		inet_aton(dst, &sin_addr(&rt.rt_dst));
	if (gateway && *gateway)
		inet_aton(gateway, &sin_addr(&rt.rt_gateway));
	if (genmask && *genmask)
		inet_aton(genmask, &sin_addr(&rt.rt_genmask));
	if (name && *name)
		rt.rt_dev = name;

	rt.rt_metric = metric;
	rt.rt_flags = RTF_UP;
	if (sin_addr(&rt.rt_gateway).s_addr)
		rt.rt_flags |= RTF_GATEWAY;
	if (sin_addr(&rt.rt_genmask).s_addr == INADDR_BROADCAST)
		rt.rt_flags |= RTF_HOST;

	/* force address family to AF_INET */
	rt.rt_dst.sa_family = AF_INET;
	rt.rt_gateway.sa_family = AF_INET;
	rt.rt_genmask.sa_family = AF_INET;

	if (ioctl(s, cmd, &rt) < 0) {
		err = errno;
		/* Existing routes on add and missing routes on delete are expected. */
		if (!(((cmd == SIOCADDRT) && (err == EEXIST)) ||
		      ((cmd == SIOCDELRT) && (err == ESRCH))))
			logerr(__FUNCTION__, __LINE__, name ? : "");
	}

	close(s);

	return err;
}

int route_error_retryable(int err)
{
	switch (err) {
	case EINTR:
	case EAGAIN:
	case ENOMEM:
	case ENOBUFS:
	case ENODEV:
	case ENETDOWN:
	case ENETUNREACH:
		return 1;
	default:
		return 0;
	}
}

int route_add(char *name, int metric, char *dst, char *gateway, char *genmask)
{
	return route_manip(SIOCADDRT, name, (metric + 1), dst, gateway, genmask);
}

int route_del(char *name, int metric, char *dst, char *gateway, char *genmask)
{
	int count = 0;

	while (route_manip(SIOCDELRT, name, (metric + 1), dst, gateway, genmask) == 0) { /* del all! */
		count++;
	}

	return count;
}

/* configure loopback interface */
void config_loopback(void)
{
	/* bring down loopback interface */
	if (is_intf_up("lo") > 0)
		ifconfig("lo", 0, NULL, NULL);

	/* bring up loopback interface */
	ifconfig("lo", IFUP, "127.0.0.1", "255.0.0.0");

	/* add to routing table */
	route_add("lo", 0, "127.0.0.0", "0.0.0.0", "255.0.0.0");
}

#ifdef TCONFIG_IPV6
static int ipv6_route_manip(int cmd, const char *name, int metric, const char *dst, const char *gateway, int flags)
{
	char addr[INET6_ADDRSTRLEN], *ptr;
	int s, err = 0;
	struct in6_rtmsg rt;
	
	logmsg(LOG_DEBUG, "*** %s: cmd=[%s] name=[%s] addr=[%s] gateway=[%s] metric=[%d] flags=[0x%08x]", __FUNCTION__, cmd == SIOCADDRT ? "ADD" : "DEL", name ? : "", dst ? : "", gateway ? : "", metric ? : 0, flags ? : 0);

	/* open a raw socket to the kernel */
	if ((s = socket(AF_INET6, SOCK_DGRAM, 0)) < 0)
		return errno;

	/* fill in rtentry */
	memset(&rt, 0, sizeof(rt));
	if (dst && *dst) {
		strlcpy(addr, dst, sizeof(addr));
		ptr = strchr(addr, '/');
		if (ptr) {
			*ptr++ = '\0';
			rt.rtmsg_dst_len = atoi(ptr);
		} else
			rt.rtmsg_dst_len = 128;
		inet_pton(AF_INET6, addr, &rt.rtmsg_dst);
	}
	if (gateway && *gateway)
		inet_pton(AF_INET6, gateway, &rt.rtmsg_gateway);
	rt.rtmsg_metric = metric;
	rt.rtmsg_flags = RTF_UP;
	if (!IN6_IS_ADDR_UNSPECIFIED(&rt.rtmsg_gateway))
		rt.rtmsg_flags |= RTF_GATEWAY;
	if (rt.rtmsg_dst_len == 128)
		rt.rtmsg_flags |= RTF_HOST;
	rt.rtmsg_flags |= flags;

	if (name && *name) {
		rt.rtmsg_ifindex = if_nametoindex(name);
		if (rt.rtmsg_ifindex == 0) {
			err = errno;
			logerr(__FUNCTION__, __LINE__, name ? : "");
			goto error;
		}
	}

	if (ioctl(s, cmd, &rt) < 0) {
		err = errno;
		/* Existing routes on add and missing routes on delete are expected. */
		if (!(((cmd == SIOCADDRT) && (err == EEXIST)) ||
		      ((cmd == SIOCDELRT) && (err == ESRCH))))
			logerr(__FUNCTION__, __LINE__, name ? : "");
	}

error:
	close(s);
	return err;
}

int _ipv6_route_add(const char *name, int metric, const char *dst, const char *gateway, int flags)
{
	return ipv6_route_manip(SIOCADDRT, name, metric, dst, gateway, flags);
}

int ipv6_route_add(const char *name, int metric, const char *dst, const char *gateway)
{
	return ipv6_route_manip(SIOCADDRT, name, metric, dst, gateway, 0);
}

int ipv6_route_del(const char *name, int metric, const char *dst, const char *gateway)
{
	return ipv6_route_manip(SIOCDELRT, name, metric, dst, gateway, 0);
}

int ipv6_mapaddr4(struct in6_addr *addr6, int ip6len, struct in_addr *addr4, int ip4mask)
{
	int i = ip6len >> 5;
	int m = ip6len & 0x1f;
	int ret = ip6len + 32 - ip4mask;
	u_int32_t addr = 0;
	u_int32_t mask = 0xffffffffUL << ip4mask;

	if (ip6len > 128 || ip4mask > 32 || ret > 128)
		return 0;
	if (ip4mask == 32)
		return ret;

	if (addr4)
		addr = ntohl(addr4->s_addr) << ip4mask;

	addr6->s6_addr32[i] &= ~htonl(mask >> m);
	addr6->s6_addr32[i] |= htonl(addr >> m);
	if (m) {
		i++;
		addr6->s6_addr32[i] &= ~htonl(mask << (32 - m));
		addr6->s6_addr32[i] |= htonl(addr << (32 - m));
	}

	return ret;
}
#endif

#ifdef TCONFIG_BCMARM
int vlan_interfaces_ready(void)
{
	struct vlan_ioctl_args args = { 0 };
	struct ifreq ifr;
	unsigned char mac[ETHER_ADDR_LEN];
	char key[24], path[64], member[IFNAMSIZ], bridge[IFNAMSIZ];
	int slot, br, vid, s, management = 0;

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return 0;
	for (slot = 0; slot < TOMATO_VLANNUM; slot++) {
		const char *hwname;

		snprintf(key, sizeof(key), "vlan%dhwname", slot);
		hwname = nvram_safe_get(key);
		if (!*hwname)
			continue;
		snprintf(key, sizeof(key), "%smacaddr", hwname);
		if (!ether_atoe(nvram_safe_get(key), mac))
			goto failed;
		snprintf(key, sizeof(key), "vlan%dvid", slot);
		vid = nvram_get_int(key);
		if (vid < 1 || vid > 4094)
			vid = slot;
		snprintf(args.device1, sizeof(args.device1), "vlan%d", vid);
		args.cmd = GET_VLAN_VID_CMD;
		if (ioctl(s, SIOCGIFVLAN, &args) < 0 || args.u.VID != vid)
			goto failed;
		args.cmd = GET_VLAN_REALDEV_NAME_CMD;
		if (ioctl(s, SIOCGIFVLAN, &args) < 0)
			goto failed;
		strlcpy(ifr.ifr_name, args.u.device2, sizeof(ifr.ifr_name));
		if (ioctl(s, SIOCGIFHWADDR, &ifr) < 0 ||
		    ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER ||
		    memcmp(ifr.ifr_hwaddr.sa_data, mac, sizeof(mac)) != 0 ||
		    ioctl(s, SIOCGIFFLAGS, &ifr) < 0 || !(ifr.ifr_flags & IFF_UP))
			goto failed;

		snprintf(member, sizeof(member), "vlan%d", slot);
		for (br = 0; br < BRIDGE_COUNT; br++) {
			strlcpy(bridge, bridge_nvram_get(br, "ifname", key, sizeof(key)), sizeof(bridge));
			get_bridge_nvram_key(br, "ifnames", key, sizeof(key));
			if (!*bridge || !nvram_contains_word(key, member))
				continue;
			snprintf(path, sizeof(path), "/sys/class/net/%s/brif/%s", bridge, args.device1);
			if (access(path, F_OK) != 0)
				goto failed;
			if (!br) {
				strlcpy(ifr.ifr_name, bridge, sizeof(ifr.ifr_name));
				if (ioctl(s, SIOCGIFFLAGS, &ifr) < 0 || !(ifr.ifr_flags & IFF_UP))
					goto failed;
				management = 1;
			}
		}
	}
	close(s);
	return management;

failed:
	close(s);
	return 0;
}
#endif

/* configure/start vlan interface(s) based on nvram settings */
void start_vlan(void)
{
	int s;
	struct ifreq ifr;
#ifdef TCONFIG_BCMARM
	struct if_nameindex *interfaces, *iface;
#endif
	int i, j;
	unsigned char ea[ETHER_ADDR_LEN];

#if !defined(CONFIG_BCMWL6) && !defined(TCONFIG_BLINK) /* only mips RT branch */
	int vlan0tag = nvram_get_int("vlan0tag");
#endif

	if ((strtoul(nvram_safe_get("boardflags"), NULL, 0) & BFL_ENETVLAN) == 0)
		return;

	/* set vlan i/f name to style "vlan<ID>" */
	eval("vconfig", "set_name_type", "VLAN_PLUS_VID_NO_PAD");

	if ((s = socket(AF_INET, SOCK_RAW, IPPROTO_RAW)) < 0)
		return;
#ifdef TCONFIG_BCMARM
	/* Interfaces can have higher indices after reloading the Ethernet driver. */
	interfaces = if_nameindex();
	if (!interfaces) {
		close(s);
		return;
	}
#endif

	for (i = 0; i < TOMATO_VLANNUM; i ++) {
		char nvvar_name[16];
		char vlan_id[16];
		char *hwname, *hwaddr;
		char prio[8];
		int vid_map;

		/* get the address of the EMAC on which the VLAN sits */
		snprintf(nvvar_name, sizeof(nvvar_name), "vlan%dhwname", i);
		if (!(hwname = nvram_get(nvvar_name)) || !*hwname)
			continue;
		snprintf(nvvar_name, sizeof(nvvar_name), "%smacaddr", hwname);
		if (!(hwaddr = nvram_get(nvvar_name)))
			continue;

		/* find the interface name to which the address is assigned */
#ifdef TCONFIG_BCMARM
		if (!ether_atoe(hwaddr, ea))
			continue;
		for (iface = interfaces; iface->if_index; iface++) {
			strlcpy(ifr.ifr_name, iface->if_name, sizeof(ifr.ifr_name));
#else
		ether_atoe(hwaddr, ea);
		for (j = 1; j <= DEV_NUMIFS; j ++) {
			ifr.ifr_ifindex = j;
			if (ioctl(s, SIOCGIFNAME, &ifr))
				continue;
#endif
			if (ioctl(s, SIOCGIFHWADDR, &ifr))
				continue;
			if (ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER)
				continue;
			if (!bcmp(ifr.ifr_hwaddr.sa_data, ea, ETHER_ADDR_LEN))
				break;
		}
#ifdef TCONFIG_BCMARM
		if (!iface->if_index)
#else
		if (j > DEV_NUMIFS)
#endif
			continue;
		if (ioctl(s, SIOCGIFFLAGS, &ifr))
			continue;
		if (!(ifr.ifr_flags & IFF_UP))
			ifconfig(ifr.ifr_name, IFUP, 0, 0);

		/* vlan ID mapping */
		snprintf(nvvar_name, sizeof(nvvar_name), "vlan%dvid", i);
		vid_map = nvram_get_int(nvvar_name);
		if ((vid_map < 1) || (vid_map > 4094)) {
#if !defined(CONFIG_BCMWL6) && !defined(TCONFIG_BLINK) /* only mips RT branch */
			vid_map = vlan0tag | i;
#else
			vid_map = i;
#endif
		}

		/* create the VLAN interface */
		snprintf(vlan_id, sizeof(vlan_id), "%d", vid_map);

		eval("vconfig", "add", ifr.ifr_name, vlan_id);

		/* setup ingress map (vlan->priority => skb->priority) */
		snprintf(vlan_id, sizeof(vlan_id), "vlan%d", vid_map);
		for (j = 0; j < VLAN_NUMPRIS; j ++) {
			snprintf(prio, sizeof(prio), "%d", j);

			eval("vconfig", "set_ingress_map", vlan_id, prio, prio);
		}
	}

#ifdef TCONFIG_BCMARM
	if_freenameindex(interfaces);
#endif
	close(s);
}

/* stop/rem vlan interface(s) based on nvram settings */
void stop_vlan(void)
{
	int i;
	int vid_map;
	char nvvar_name[16];
	char vlan_id[16];
	char *hwname;
#if !defined(CONFIG_BCMWL6) && !defined(TCONFIG_BLINK) /* only mips RT branch */
	int vlan0tag = nvram_get_int("vlan0tag");
#endif

	if ((strtoul(nvram_safe_get("boardflags"), NULL, 0) & BFL_ENETVLAN) == 0)
		return;

	for (i = 0; i < TOMATO_VLANNUM; i ++) {
		/* get the address of the EMAC on which the VLAN sits */
		snprintf(nvvar_name, sizeof(nvvar_name), "vlan%dhwname", i);
		if (!(hwname = nvram_get(nvvar_name)) || !*hwname)
			continue;

		/* vlan ID mapping */
		snprintf(nvvar_name, sizeof(nvvar_name), "vlan%dvid", i);
		vid_map = nvram_get_int(nvvar_name);
		if ((vid_map < 1) || (vid_map > 4094)) {
#if !defined(CONFIG_BCMWL6) && !defined(TCONFIG_BLINK) /* only mips RT branch */
			vid_map = vlan0tag | i;
#else
			vid_map = i;
#endif
		}

		/* remove the VLAN interface */
		snprintf(vlan_id, sizeof(vlan_id), "vlan%d", vid_map);

		eval("vconfig", "rem", vlan_id);
	}
}
