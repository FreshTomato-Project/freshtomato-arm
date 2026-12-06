<!DOCTYPE html>
<!--
	Tomato GUI
	Copyright (C) 2006-2010 Jonathan Zarate
	http://www.polarcloud.com/tomato/

	Tinc Web GUI
	Copyright (C) 2014-2022 Lance Fredrickson
	lancethepants@gmail.com

	For use with Tomato Firmware only.
	No part of this file may be used without permission.
-->
<html lang="en-GB">
<head>
<meta http-equiv="content-type" content="text/html;charset=utf-8">
<meta name="robots" content="noindex,nofollow">
<title>[<% ident(); %>] Tinc Mesh VPN</title>
<link rel="stylesheet" type="text/css" href="tomato.css?r=@GIT_HASH@">
<% css(); %>
<script src="isup.jsx?_http_id=<% nv(http_id); %>"></script>
<script src="tomato.js?r=@GIT_HASH@"></script>

<script>

//	<% nvram("tinc_enable,tinc_name,tinc_devicetype,tinc_mode,tinc_vpn_netmask,tinc_private_rsa,tinc_private_ed25519,tinc_custom,tinc_hosts,tinc_firewall,tinc_manual_firewall,tinc_manual_tinc_up,tinc_poll,tinc_tinc_up,tinc_tinc_down,tinc_host_up,tinc_host_down,tinc_subnet_up,tinc_subnet_down"); %>

var cprefix = 'vpn_tinc';
var tabs = [['config','Config'],['hosts','Hosts'],['scripts','Scripts'],['keys','Generate Keys'],['status','Status'],['topology','Topology']];
var tinc_compression = [['0','0 - None'],['1','1 - Fast zlib'],['2','2'],['3','3'],['4','4'],['5','5'],['6','6'],['7','7'],['8','8'],['9','9 - Best zlib'],['10','10 - Fast lzo'],['11','11 - Best lzo'],['12','12 - lz4']];
var cmd = null;
var cmdresult = '';
var changed = 0;
var ref = new TomatoRefresh('shell.cgi', 'action=execute&command='+escapeCGI("/usr/sbin/tinc dump nodes | /bin/busybox awk '{print $1}' | while IFS= read -r host; do case \"$host\" in ''|*[!A-Za-z0-9_]*) exit 1;; esac; /usr/sbin/tinc info \"$host\" || exit 1; done && printf '\\n__TINC_END__\\n'"), 0, cprefix+'_refresh');
ref.refresh = function(text) {
	try {
		var cmdresult = '';
		eval(text);
		topologyNodes = parseTopology(cmdresult);
		drawTopology();
	} catch (e) { topologyError('Unable to read topology: '+e.message); }
};
var topologyNodes = [];

function show() {
	var d = isup.tincd;

	countButton += 1;
	var e = E('_tinc_button');
	e.value = (d ? 'Stop' : 'Start')+' Now';
	e.setAttribute('onclick', 'javascript:toggle(\'tinc\','+d+');');
	if (d && serviceLastUp[0] != d && E('topology-tab').style.display != 'none')
		updateTopology();
	if (serviceLastUp[0] != d || countButton > 6) {
		e.disabled = 0;
		E('spin').style.display = 'none';
	}
	if (serviceLastUp[0] != d || countButton > 6) {
		serviceLastUp[0] = d;
		countButton = 0;
	}

	E('_tinc_notice').innerHTML = (d ? '<span class="service_up"><span class="servup_image">▲ <\/span>Up<\/span>' : '<span class="service_down"><span class="servdn_image">▽ <\/span>Down<\/span>');
	E('edges').disabled = !d;
	E('connections').disabled = !d;
	E('subnets').disabled = !d;
	E('nodes').disabled = !d;
	E('info').disabled = !d;
	E('hostselect').disabled = !d;
	E('refresh-button').disabled = !d;
	if (!d) {
		if (ref.running) ref.stop();
		topologyError('Tinc is stopped.');
	}

	var fom = E('t_fom');
	if (d && changed) /* up and config changed? force restart on save */
		fom._service.value = 'tinc-restart';
	else
		fom._service.value = '';

	updateNodes();
}

function toggle(service, isup) {
	var data = th.getAllData();
	var s = '';
	for (var i = 0; i < data.length; ++i)
		s += data[i].join('<')+'>';

	if (nvram.tinc_hosts != s)
		changed = 1;

	if (!save_pre()) return;
	if (changed) alert('Configuration changes detected - will be saved');

	serviceLastUp[0] = isup;
	countButton = 0;

	E('_'+service+'_button').disabled = 1;
	E('spin').style.display = 'inline';

	elem.display(E('status-result'), !isup);
	if (!isup)
		elem.setInnerHTML(E('status-result'), '');

	var fom = E('t_fom');
	fom._service.value = service+(isup ? '-stop' : '-start');

	save(1);
}

var th = new TomatoGrid();

th.resetNewEditor = function() {
	var f = fields.getAll(this.newEditor);
	f[0].checked = 0;
	f[1].value = '';
	f[2].value = '';
	f[3].value = '';
	f[4].selectedIndex = 0;
	f[5].value = '';
	E('_host_rsa_key').value = '';
	E('_host_ed25519_key').value = '';
	E('_host_custom').value = '';
	ferror.clearAll(fields.getAll(this.newEditor));
	ferror.clear(E('_host_ed25519_key'));
}

th.setup = function() {
	this.init('th-grid', '', 50, [
		{ type: 'checkbox', prefix: '<div class="centered">', suffix: '<\/div>' },
		{ type: 'text', maxlen: 30 },
		{ type: 'text', maxlen: 100 },
		{ type: 'text', maxlen: 5 },
		{ type: 'select', options: tinc_compression },
		{ type: 'text', maxlen: 20 },
		{ type: 'textarea', proxy: '_host_rsa_key' },
		{ type: 'textarea', proxy: '_host_ed25519_key' },
		{ type: 'textarea', proxy: '_host_custom' }
	]);
	this.headerSet(['ConnectTo','Name','Address','Port','Compression','Subnet']);
	var nv = nvram.tinc_hosts.split('>');
	for (var i = 0; i < nv.length; ++i) {
		var t = nv[i].split('<');
		if (t.length == 9) {
			t[0] *= 1;
			this.insertData(-1, t);
		}
	}
	th.showNewEditor();
}

th.dataToView = function(data) {
	return [(data[0] != '0') ? '&#x2b50' : '', escapeHTML(''+data[1]), escapeHTML(''+data[2]), escapeHTML(''+data[3]), escapeHTML(''+data[4]), escapeHTML(''+data[5])];
}

th.fieldValuesToData = function(row) {
	var f = fields.getAll(row);

	return [f[0].checked ? 1 : 0, f[1].value, f[2].value, f[3].value, f[4].value, f[5].value, E('_host_rsa_key').value, E('_host_ed25519_key').value, E('_host_custom').value];
}

th.rpDel = function(e) {
	changed = 1;
	e = PR(e);
	TGO(e).moving = null;
	e.parentNode.removeChild(e);
	this.recolor();
	this.resort();
	this.rpHide();
}

th.verifyFields = function(row, quiet) {
	var f = fields.getAll(row);
	changed = 1;
	var ok = 1;

	if (f[1].value == '') {
		ferror.set(f[1], 'Host Name is required', quiet || !ok);
		ok = 0;
	}
	else if (!f[1].value.match(/^[A-Za-z0-9_]+$/)) {
		ferror.set(f[1], 'Invalid Host Name. Only A-Z, 0-9 and "_" are allowed', quiet || !ok);
		ok = 0;
	}
	else
		ferror.clear(f[1]);

	if (f[0].checked && f[2].value == '') {
		ferror.set(f[2], 'Address must be supplied when ConnectTo is checked', quiet || !ok);
		ok = 0;
	}
	else
		ferror.clear(f[2]);

	if (!f[3].value == '') {
		if (!v_port(f[3], quiet || !ok))
			ok = 0;
	}

	if (E('_tinc_devicetype').value == 'tun') {
		if ((!v_subnet(f[5], 1)) && (!v_ip(f[5], 1))) {
			ferror.set(f[5], 'Invalid Subnet or IP address', quiet || !ok);
			ok = 0;
		}
		else
			ferror.clear(f[5]);
	}
	else if (E('_tinc_devicetype').value == 'tap') {
		if (f[5].value != '') {
			ferror.set(f[5], 'Subnet must be left blank when using the TAP Interface Type', quiet || !ok);
			ok = 0;
		}
		else
			ferror.clear(f[5]);
	}

	if (E('_host_ed25519_key').value == '') {
		ferror.set(E('_host_ed25519_key'), 'Ed25519 Public Key is required', quiet || !ok);
		ok = 0;
	}
	else
		ferror.clear(E('_host_ed25519_key'));

	return ok;
}

function spin(x, which) {
	E(which).style.display = (x ? 'inline-block' : 'none');
	if (!x)
		cmd = null;
}

/* Borrowed from http://snipplr.com/view/14074/ */
String.prototype.between = function(prefix, suffix) {
	s = this;
	var i = s.indexOf(prefix);
	if (i >= 0)
		s = s.substring(i+prefix.length);
	else
		return '';

	if (suffix) {
		i = s.indexOf(suffix);
		if (i >= 0)
			s = s.substring(0, i);
		else
			return '';
	}

	return s;
}

function displayKeys() {
	E('_rsa_private_key').value = '-----BEGIN RSA PRIVATE KEY-----\n'+cmdresult.between('-----BEGIN RSA PRIVATE KEY-----\n','\n-----END RSA PRIVATE KEY-----')+'\n-----END RSA PRIVATE KEY-----';
	E('_rsa_public_key').value = '-----BEGIN RSA PUBLIC KEY-----\n'+cmdresult.between('-----BEGIN RSA PUBLIC KEY-----\n','\n-----END RSA PUBLIC KEY-----')+'\n-----END RSA PUBLIC KEY-----';
	E('_ed25519_private_key').value = '-----BEGIN ED25519 PRIVATE KEY-----\n'+cmdresult.between('-----BEGIN ED25519 PRIVATE KEY-----\n','\n-----END ED25519 PRIVATE KEY-----')+'\n-----END ED25519 PRIVATE KEY-----';
	E('_ed25519_public_key').value = cmdresult.between('-----END ED25519 PRIVATE KEY-----\n','\n');

	cmdresult = '';
	spin(0, 'generateWait');
	E('execb').disabled = 0;
}

function generateKeys() {
	E('execb').disabled = 1;
	spin(1, 'generateWait');

	E('_rsa_private_key').value = '';
	E('_rsa_public_key').value = '';
	E('_ed25519_private_key').value = '';
	E('_ed25519_public_key').value = '';

	cmd = new XmlHttp();
	cmd.onCompleted = function(text, xml) {
		eval(text);
		displayKeys();
	}
	cmd.onError = function(x) {
		cmdresult = 'ERROR: '+x;
		displayKeys();
	}

	var c = '/bin/rm -rf /etc/keys \n\
		/bin/mkdir /etc/keys \n\
		/bin/echo -e \'\n\n\n\n\' | /usr/sbin/tinc -c /etc/keys generate-keys \n\
		/bin/cat /etc/keys/rsa_key.priv \n\
		/bin/cat /etc/keys/rsa_key.pub \n\
		/bin/cat /etc/keys/ed25519_key.priv \n\
		/bin/cat /etc/keys/ed25519_key.pub';
	cmd.post('shell.cgi', 'action=execute&command='+escapeCGI(c.replace(/\r/g, '')));
}

function displayStatus() {
	elem.setInnerHTML(E('status-result'), escapeText(cmdresult));
	cmdresult = '';
	spin(0, 'statusWait');
}

function updateStatus(type) {
	elem.setInnerHTML(E('status-result'), '');
	spin(1, 'statusWait');

	cmd = new XmlHttp();
	cmd.onCompleted = function(text, xml) {
		eval(text);
		displayStatus();
	}
	cmd.onError = function(x) {
		cmdresult = 'ERROR: '+x;
		displayStatus();
	}

	if (type != 'info')
		var c = '/usr/sbin/tinc dump '+type+'\n';
	else {
		var selects = E('hostselect');
		var c = '/usr/sbin/tinc '+type+' '+selects.options[selects.selectedIndex].text+'\n';
	}

	cmd.post('shell.cgi', 'action=execute&command='+escapeCGI(c.replace(/\r/g, '')));
	updateNodes();
}

function displayNodes() {
	var hostselect = E('hostselect');
	var selected = hostselect.value;

	while (hostselect.firstChild)
		hostselect.removeChild(hostselect.firstChild);

	var hosts = cmdresult.split('\n');

	for (var i = 0; i < hosts.length; ++i) {
		if (hosts[i] != '') {
			hostselect.options[hostselect.options.length] = new Option(hosts[i],hosts[i]);
			if (hosts[i] == selected)
				hostselect.value = selected;
		}
	}
	cmdresult = '';
}

function updateNodes() {
	if (isup.tincd) {
		cmd = new XmlHttp();
		cmd.onCompleted = function(text, xml) {
			eval(text);
			displayNodes();
		}
		cmd.onError = function(x) {
			cmdresult = 'ERROR: '+x;
			displayNodes();
		}

		var c = '/usr/sbin/tinc dump nodes | /bin/busybox awk \'{print $1}\'';
		cmd.post('shell.cgi', 'action=execute&command='+escapeCGI(c.replace(/\r/g, '')));
	}
}

function tabSelect(name) {
	tgHideIcons();
	cookie.set(cprefix+'_tab', name);
	tabHigh(name);

	for (var i = 0; i < tabs.length; ++i)
		elem.display(tabs[i][0]+'-tab', (name == tabs[i][0]));
	if (name == 'topology')
		updateTopology();
}

function topologyError(message) {
	topologyNodes = [];
	E('topology-chart').innerHTML = '';
	E('topology-summary').textContent = message;
}

function updateTopology() {
	if (isup.tincd && !ref.running) {
		ref.once = 1;
		ref.start();
	}
}

function parseTopology(text) {
	/* Use exactly the Reachability reported by Status / Info, without decoding
	 * daemon-specific flags or inferring a connection from saved host settings. */
	text = text.replace(/\r/g, '');
	if (!/\n__TINC_END__\n\s*$/.test(text)) throw new Error('incomplete Tinc response');
	var parts = text.split(/^Node:[ \t]+([A-Za-z0-9_]+)[ \t]*$/m), nodes = Object.create(null), local = null;
	for (var i = 1; i < parts.length; i += 2) {
		if (nodes[parts[i]]) throw new Error('duplicate Tinc node');
		var m = parts[i+1].match(/^Reachability:[ \t]+([^\n]+)$/m);
		if (!m) throw new Error('missing Tinc reachability');
		var reach = m[1];
		var n = nodes[parts[i]] = { name: parts[i], children: [], kind: 'unknown', label: 'Key exchange pending', parent: '' };
		if (reach == 'can reach itself') {
			if (local) throw new Error('multiple local Tinc nodes');
			local = n;
			n.kind = 'local';
			n.label = 'This router';
		} else if (reach == 'unreachable') {
			n.kind = 'unreachable';
			n.label = 'Unreachable';
		} else if (/^directly with (UDP|TCP)$/.test(reach)) {
			n.kind = 'direct';
			n.label = 'Direct';
		} else if (reach != 'unknown') {
			m = reach.match(/^(?:indirectly|none, forwarded) via ([A-Za-z0-9_]+)$/);
			if (!m) throw new Error('unrecognized Tinc reachability');
			n.kind = 'relay';
			n.parent = m[1];
			n.label = 'Via '+n.parent;
		}
	}
	if (!local) throw new Error('local Tinc node missing');

	/* Configured hosts absent from the daemon stay outside the live circle. */
	nvram.tinc_hosts.split('>').forEach(function(host) {
		var h = host.split('<');
		if (h.length == 9 && /^[A-Za-z0-9_]+$/.test(h[1]) && !nodes[h[1]])
			nodes[h[1]] = { name: h[1], children: [], kind: 'unknown', label: 'Not in live mesh', parent: '' };
	});
	var list = Object.keys(nodes).sort().map(function(name) { return nodes[name]; });
	list.forEach(function(n) { if (n.kind == 'direct') n.parent = local.name; });
	list.forEach(function(n) {
		if (!n.parent) return;
		var seen = [n.name], parent = n.parent;
		while (parent != local.name) {
			if (!nodes[parent] || !nodes[parent].parent || seen.indexOf(parent) >= 0) return;
			seen.push(parent);
			parent = nodes[parent].parent;
		}
		/* Only draw complete, cycle-free paths back to this router. */
		n.linked = true;
		nodes[n.parent].children.push(n);
	});
	return [local].concat(list.filter(function(n) { return n != local; }));
}

function drawTopology() {
	var colors = { local: '#4c85b6', direct: '#37936b', relay: '#be8a38', unreachable: '#a94343', unknown: '#8b929b' };
	var top = topologyNodes.filter(function(n) { return n.kind == 'direct' && n.linked; });
	var bottom = topologyNodes.filter(function(n) { return n.kind == 'relay' && n.linked; });
	var outside = topologyNodes.filter(function(n) { return n.kind != 'local' && !n.linked; });
	var ring = [topologyNodes[0]].concat(top.slice(0, Math.ceil(top.length/2)), bottom, top.slice(Math.ceil(top.length/2)));
	var radius = ring.length > 1 ? Math.min(120, ring.length*25) : 0, captions = '';
	topologyNodes.forEach(function(n) {
		n.caption = n.linked ? '' : n.kind == 'relay' ? 'Path unavailable' : n.label;
		n.height = n.caption ? 36 : 26;
		n.width = Math.max(76, Math.min(144, 14+Math.max(n.name.length*7, n.caption.length*6)));
	});
	/* Equal angles, with only enough radius to keep the compact boxes apart. */
	ring.forEach(function(n, i) {
		n.x = Math.sin(i*2*Math.PI/ring.length);
		n.y = -Math.cos(i*2*Math.PI/ring.length);
		ring.slice(0, i).forEach(function(peer) {
			radius = Math.max(radius, Math.min((n.width+peer.width+24)/2/Math.abs(n.x-peer.x), (n.height+peer.height+24)/2/Math.abs(n.y-peer.y)));
		});
	});
	var width = Math.max(radius*2+360, Math.min(outside.length, 7)*160+20), height = Math.max(128, radius*2+60);
	var svg = '<circle cx="'+(width-180)/2+'" cy="'+(radius+36)+'" r="'+radius+'" fill="none" stroke="currentColor" stroke-opacity="0.1"/>';
	svg += '<g class="topology-legend" transform="translate('+(width-170)+' 8)"><rect width="158" height="112" rx="5" fill="var(--tomato-panel-background, #fff)" stroke="currentColor" stroke-opacity="0.1"/>';
	[['local', 'This host'], ['direct', 'Direct connection'], ['relay', 'Indirect connection'], ['unknown', 'Unconfirmed'], ['unreachable', 'Unreachable']].forEach(function(item, i) {
		svg += '<rect x="10" y="'+(10+i*20)+'" width="14" height="12" rx="3" fill="none" stroke="'+colors[item[0]]+'" stroke-width="1.5"/><text x="32" y="'+(20+i*20)+'">'+item[1]+'</text>';
	});
	svg += '</g>';
	ring.forEach(function(n) { n.x = (width-180)/2+n.x*radius; n.y = radius+36+n.y*radius; });
	if (outside.length) {
		outside.forEach(function(n, i) { n.x = 90+(i%7)*160; n.y = height+20+Math.floor(i/7)*44; });
		height += 46+Math.floor((outside.length-1)/7)*44;
	}
	function link(a, b) {
		/* A shared relay is drawn once, with branches to its destinations.
		 * Captions stay horizontal, independently of the connector angle. */
		var dx = b.x-a.x, dy = b.y-a.y;
		var start = Math.min(a.width/2/Math.abs(dx), a.height/2/Math.abs(dy)), end = Math.min(b.width/2/Math.abs(dx), b.height/2/Math.abs(dy));
		var x1 = a.x+dx*start, y1 = a.y+dy*start, x2 = b.x-dx*end, y2 = b.y-dy*end;
		var label = b.kind == 'relay' ? 'Via '+a.name : '';
		svg += '<path id="topology-path-'+b.name+'" d="M'+x1+' '+y1+' L'+x2+' '+y2+'" fill="none" stroke="'+colors[b.kind]+'" stroke-width="1.25"><title>'+escapeHTML(a.name+' → '+b.name+(label ? ': '+label : ''))+'</title></path>';
		if (label) captions += '<text class="topology-link-label" data-path="topology-path-'+b.name+'" text-anchor="middle">'+escapeHTML(label)+'</text>';
	}
	topologyNodes.forEach(function(n) {
		n.children.forEach(function(child) { link(n, child); });
	});
	svg += captions;
	topologyNodes.forEach(function(n) {
		svg += '<g class="topology-node">'+
		       '<title>'+escapeHTML(n.name+'\n'+n.label)+'</title><rect x="'+(n.x-n.width/2)+'" y="'+(n.y-n.height/2)+'" width="'+n.width+'" height="'+n.height+'" rx="5" stroke="'+colors[n.kind]+'" stroke-width="1.5"/>'+
		       '<text x="'+(n.x-n.width/2+6)+'" y="'+(n.y+(n.caption ? -3 : 4))+'" style="font-weight:bold">'+escapeHTML(n.name.length > 20 ? n.name.substring(0,19)+'…' : n.name)+'</text>'+
		       (n.caption ? '<text x="'+(n.x-n.width/2+6)+'" y="'+(n.y+11)+'" style="font-size:11px">'+escapeHTML(n.caption.length > 23 ? n.caption.substring(0,22)+'…' : n.caption)+'</text>' : '')+'</g>';
	});
	E('topology-chart').innerHTML = '<svg xmlns="http://www.w3.org/2000/svg" width="'+width+'" height="'+height+'" viewBox="0 0 '+width+' '+height+'" aria-label="Tinc VPN paths from this router">'+svg+'</svg>';
	E('topology-chart').querySelectorAll('.topology-link-label').forEach(function(text) {
		var path = E(text.getAttribute('data-path'));
		/* Use the line's available space, keeping captions clear of site boxes. */
		[0.5, 0.35, 0.65, 0.2, 0.8].some(function(t) {
			var point = path.getPointAtLength(path.getTotalLength()*t);
			text.setAttribute('x', point.x);
			text.setAttribute('y', point.y+4);
			var box = text.getBBox();
			return topologyNodes.every(function(n) {
				return box.x+box.width+4 < n.x-n.width/2 || box.x-4 > n.x+n.width/2 || box.y+box.height+4 < n.y-n.height/2 || box.y-4 > n.y+n.height/2;
			});
		});
	});
	E('topology-chart').querySelectorAll('.topology-node').forEach(function(node, i) {
		node.querySelectorAll('text').forEach(function(text) {
			if (text.getComputedTextLength() > topologyNodes[i].width-12) {
				text.setAttribute('textLength', topologyNodes[i].width-12);
				text.setAttribute('lengthAdjust', 'spacingAndGlyphs');
			}
		});
	});
	E('topology-summary').textContent = '';
}

function verifyFields(focused, quiet) {
	if (focused && focused != E('_f_tinc_enable')) /* except on/off */
		changed = 1;

	var ok = 1;

	/* Visibility Changes */
	var vis = {
		_tinc_mode: 1,
		_tinc_vpn_netmask: 1,
	};

	switch (E('_tinc_devicetype').value) {
		case 'tun':
			vis._tinc_mode = 0;
			vis._tinc_vpn_netmask = 1;
		break;
		case 'tap':
			vis._tinc_mode = 1;
			vis._tinc_vpn_netmask = 0;
		break;
	}

	switch (E('_tinc_manual_tinc_up').value) {
		case '0':
			E('_tinc_tinc_up').disabled = 1;
		break;
		case '1':
			E('_tinc_tinc_up').disabled = 0;
		break;
	}

	switch (E('_tinc_manual_firewall').value) {
		case '0':
			E('_tinc_firewall').disabled = 1;
		break;
		default:
			E('_tinc_firewall').disabled = 0;
		break;
	}

	for (a in vis) {
		b = E(a);
		c = vis[a];
		b.disabled = (c != 1);
		PR(b).style.display = c ? '' : 'none';
	}

	/* Element Verification */
	if (E('_tinc_name').value == '' && E('_f_tinc_enable').checked) {
		ferror.set(E('_tinc_name'), 'Host Name is required when \'Enable on Start\' is checked', quiet || !ok);
		ok = 0;
	}
	else
		ferror.clear(E('_tinc_name'));

	if (E('_tinc_private_ed25519').value == '' && E('_tinc_custom').value == '' && E('_f_tinc_enable').checked) {
		ferror.set(E('_tinc_private_ed25519'), 'Ed25519 Private Key is required when \'Enable on Start\' is checked', quiet || !ok);
		ok = 0;
	}
	else
		ferror.clear(E('_tinc_private_ed25519'));

	if (!v_netmask('_tinc_vpn_netmask', quiet || !ok))
		ok = 0;

	if (!v_range('_tinc_poll', quiet || !ok, 0, 1440))
		ok = 0;

	if (!E('_host_ed25519_key').value == '')
		ferror.clear(E('_host_ed25519_key'));

	var hostdefined = 0;
	var hosts = th.getAllData();
	for (var i = 0; i < hosts.length; ++i) {
		if (hosts[i][1] == E('_tinc_name').value) {
			hostdefined = 1;
			break;
		}
	}

	if (!hostdefined && E('_f_tinc_enable').checked) {
		ferror.set(E('_tinc_name'), 'Host Name \''+E('_tinc_name').value+'\' must be defined in the hosts area when \'Enable on Start\' is checked', quiet || !ok);
		ok = 0;
	}
	else
		ferror.clear(E('_tinc_name'));

	return ok;
}

function save_pre() {
	if (th.isEditing())
		return 0;
	if (!verifyFields(null, 0))
		return 0;
	return 1;
}

function save(nomsg) {
	save_pre();
	if (!nomsg) show(); /* update '_service' field first */

	var data = th.getAllData();
	var s = '';
	for (var i = 0; i < data.length; ++i)
		s += data[i].join('<')+'>';

	var fom = E('t_fom');
	fom.tinc_hosts.value = s;
	nvram.tinc_hosts = s;
	fom.tinc_enable.value = fom.f_tinc_enable.checked ? 1 : 0;
	fom._nofootermsg.value = (nomsg ? 1 : 0);

	form.submit(fom, 1);

	changed = 0;
}

function earlyInit() {
	ref.initPage(0, 0);
	tabSelect(cookie.get(cprefix+'_tab') || 'config');
	show();
	verifyFields(null, 1);
	insOvl();
}

function init() {
	th.recolor();
	th.resetNewEditor();
	restoreVisibility(cprefix, 'hosts');

	updateNodes();
	/* Keep service polling independent of the topology refresh controls. */
	up.start = function() {
		var request = new XmlHttp();
		request.onCompleted = function(text) { up.refresh(text); up.timer.start(5000); };
		request.onError = function() { up.timer.start(5000); };
		request.post('isup.jsx', '');
	};
	up.timer.start(250);
	eventHandler();
}
</script>
</head>

<body onload="init()">
<form id="t_fom" method="post" action="tomato.cgi">
<table id="container">
<tr><td colspan="2" id="header">
	<div class="title"><a href="/">FreshTomato</a></div>
	<div class="version">Version <% version(); %> on <% nv("t_model_name"); %><span class="blinking bl2"><script><% anonupdate(); %> anon_update()</script>&nbsp;</span></div>
</td></tr>
<tr id="body"><td id="navi"><script>navi()</script></td>
<td id="content">
<div id="ident"><% ident(); %> | <script>wikiLink();</script></div>

<!-- / / / -->

<input type="hidden" name="_nextpage" value="vpn-tinc.asp">
<input type="hidden" name="_service" value="">
<input type="hidden" name="_nofootermsg">
<input type="hidden" name="tinc_enable">
<input type="hidden" name="tinc_hosts">

<!-- / / / -->

<div class="section-title">Tinc Mesh VPN Status</div>
<div class="section">
	<div class="fields">
		<span id="_tinc_notice"></span><input type="button" id="_tinc_button">&nbsp; <img src="spin.svg" alt="" id="spin">
	</div>
</div>

<!-- / / / -->

<div class="section-title" id="tinc-title"><span class="tincsvg">&nbsp;</span>Tinc Configuration</div>
<script>
	tabCreate.apply(this, tabs);

	W('<div id="tab-area"><\/div>');

	/* -------- BEGIN CONFIG TAB ----------- */
	W('<div id="config-tab">');
	W('<div class="section">');
	createFieldTable('', [
		{ title: 'Enable on Start', name: 'f_tinc_enable', type: 'checkbox', value: (nvram.tinc_enable == 1) },
		{ title: 'Poll Interval', name: 'tinc_poll', type: 'text', maxlen: 4, size: 5, value: nvram.tinc_poll, suffix: ' <small>minutes; 0 to disable<\/small>' },
		{ title: 'Interface Type', name: 'tinc_devicetype', type: 'select', options: [['tun','TUN'],['tap','TAP']], value: nvram.tinc_devicetype },
		{ title: 'Mode', name: 'tinc_mode', type: 'select', options: [['switch','Switch'],['hub','Hub']], value: nvram.tinc_mode },
		{ title: 'VPN Netmask', name: 'tinc_vpn_netmask', type: 'text', maxlen: 15, size: 25, value: nvram.tinc_vpn_netmask,  suffix: ' <small>netmask for the entire VPN network<\/small>' },
		{ title: 'Host Name', name: 'tinc_name', type: 'text', maxlen: 30, size: 25, value: nvram.tinc_name, suffix: ' <small>must also be defined in the \'Hosts\' area<\/small>' },
		{ title: 'Ed25519 Private Key', name: 'tinc_private_ed25519', type: 'textarea', value: nvram.tinc_private_ed25519 },
		{ title: 'RSA Private Key *', name: 'tinc_private_rsa', type: 'textarea', value: nvram.tinc_private_rsa },
		{ title: 'Custom', name: 'tinc_custom', type: 'textarea', value: nvram.tinc_custom }
	]);

	W('<small><b style="font-size: 1.5em">*<\/b> Only required to create legacy connections with tinc1.0 nodes.<\/small>');
	W('<\/div><\/div>');
	/* -------- END CONFIG TAB ----------- */

	/* -------- BEGIN HOSTS TAB ----------- */
	W('<div id="hosts-tab">');
	W('<div class="section">');
	W('<div class="tomato-grid" id="th-grid"><\/div>');

	th.setup();

	createFieldTable('', [
		{ title: 'Ed25519 Public Key', name: 'host_ed25519_key', type: 'textarea' },
		{ title: 'RSA Public Key *', name: 'host_rsa_key', type: 'textarea' },
		{ title: 'Custom', name: 'host_custom', type: 'textarea' }
	]);

	W('<small><b style="font-size: 1.5em">*<\/b> Only required to create legacy connections with tinc1.0 nodes.<\/small>');
	W('<\/div>');

	writeToggleSectionTitle('Notes', 'hosts');
	W('<div class="section" id="sesdiv_hosts" style="display:none">');
	W('<ul>');
	W('<li><b>ConnectTo<\/b> - Tinc will try to establish a meta-connection to the host. Requires the Address field.');
	W('<li><b>Name<\/b> - Name of the host. There must be an entry for this host.');
	W('<li><b>Address<\/b> <i>(optional)<\/i> - Must resolve to the external IP address where the host can be reached.');
	W('<li><b>Port<\/b> <i>(optional)<\/i> - Port the host listens on. If empty the default value (655) is used.');
	W('<li><b>Compression<\/b> - Level of compression used for UDP packets. Possible values are ');
	W('0 (off), 1 (fast zlib) and any integer up to 9 (best zlib), 10 (fast lzo), 11 (best lzo), and 12 (lz4)');
	W('<li><b>Subnet<\/b> - Subnet which the host will serve.');
	W('<\/ul>');
	W('<\/div><\/div>');
	/* ---------- END HOSTS TAB ------------ */

	/* -------- BEGIN SCRIPTS TAB ----------- */
	W('<div id="scripts-tab">');
	W('<div class="section">');

	createFieldTable('', [
		{ title: 'Firewall Rules', name: 'tinc_manual_firewall', type: 'select', options: [['0','Automatic'],['1','Additional'],['2','Manual']], value: nvram.tinc_manual_firewall },
		{ title: 'Firewall', name: 'tinc_firewall', type: 'textarea', value: nvram.tinc_firewall },
		{ title: 'tinc-up creation', name: 'tinc_manual_tinc_up', type: 'select', options: [['0','Automatic'],['1','Manual']], value: nvram.tinc_manual_tinc_up },
		{ title: 'tinc-up', name: 'tinc_tinc_up', type: 'textarea', value: nvram.tinc_tinc_up },
		{ title: 'tinc-down', name: 'tinc_tinc_down', type: 'textarea', value: nvram.tinc_tinc_down },
		{ title: 'host-up', name: 'tinc_host_up', type: 'textarea', value: nvram.tinc_host_up },
		{ title: 'host-down', name: 'tinc_host_down', type: 'textarea', value: nvram.tinc_host_down },
		{ title: 'subnet-up', name: 'tinc_subnet_up', type: 'textarea', value: nvram.tinc_subnet_up },
		{ title: 'subnet-down', name: 'tinc_subnet_down', type: 'textarea', value: nvram.tinc_subnet_down }
	]);

	W('<\/div><\/div>');
	/* -------- END SCRIPTS TAB ----------- */

	/* -------- BEGIN KEYS TAB ----------- */
	W('<div id="keys-tab">');
	W('<div class="section">');

	createFieldTable('', [
		{ title: 'Ed25519 Private Key', name: 'ed25519_private_key', type: 'textarea', value: "" },
		{ title: 'Ed25519 Public Key', name: 'ed25519_public_key', type: 'textarea', value: "" },
		{ title: 'RSA Private Key', name: 'rsa_private_key', type: 'textarea', value: "" },
		{ title: 'RSA Public Key', name: 'rsa_public_key', type: 'textarea', value: "" }
	]);

	W('<input type="button" value="Generate Keys" onclick="generateKeys()" id="execb"> ');
	W('<div style="display:none" id="generateWait"> Please wait... <img src="spin.svg" alt="" style="vertical-align:middle"><\/div>');
	W('<\/div><\/div>');
	/* -------- END KEYS TAB ----------- */

	/* -------- BEGIN STATUS TAB ---------- */
	W('<div id="status-tab">');
	W('<div class="fields">');

	W('<div class="section">');
	W('<\/div>');

	W('<div class="section">');
	W('<div class="vpn-status-btn"><input type="button" value="Edges" onclick="updateStatus(\'edges\')" id="edges" style="min-width:85px"><\/div>');
	W('<div class="vpn-status-btn"><input type="button" value="Subnets" onclick="updateStatus(\'subnets\')" id="subnets" style="min-width:85px"><\/div>');
	W('<div class="vpn-status-btn"><input type="button" value="Connections" onclick="updateStatus(\'connections\')" id="connections" style="min-width:85px"><\/div>');
	W('<div class="vpn-status-btn"><input type="button" value="Nodes" onclick="updateStatus(\'nodes\')" id="nodes" style="min-width:85px"><\/div>');
	W('<div style="display:none;padding-left:5px" id="statusWait"> Please wait... <img src="spin.svg" alt="" style="vertical-align:top"><\/div>');
	W('<\/div>');

	W('<div class="section">');
	W('<div><input type="button" value="Info" onclick="updateStatus(\'info\')" id="info" style="min-width:85px"> <select id="hostselect" style="min-width:85px"><\/select><\/div>');
	W('<pre id="status-result" class="status-result"><\/pre>');
	W('<\/div>');
	W('<\/div><\/div>');
	/* -------- END KEY TAB ----------- */
</script>

<div id="topology-tab">
	<div class="section">
		<span id="topology-summary" role="status"></span>
		<div id="topology-chart"></div>
		<script>genStdRefresh(1, 2, 'ref.toggle()');</script>
	</div>
</div>

<!-- / / / -->

<div class="section-title" id="tinc-tutorial">Tutorial</div>
<div class="section">
	<ul>
		<li><a href="https://www.linksysinfo.org/index.php?threads/tinc-mesh-vpn.70257/" class="new_window">At this address</a> you can find a good one.</li>
	</ul>
</div>

<!-- / / / -->

<script>writeFooter();</script>

</td></tr>
</table>
</form>
<script>earlyInit();</script>
</body>
</html>
