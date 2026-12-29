<!DOCTYPE html>
<!--
	advanced-adblock-v3.asp: Adblock v3

	Choose blocklists, manage exceptions and enable daily updates.

	FreshTomato GUI
	Copyright (C) 2026 FreshTomato
	https://www.freshtomato.org/
	For use with Tomato Firmware only.
	No part of this file may be used without permission.
-->
<html lang="en-GB">
<head>
<meta http-equiv="content-type" content="text/html;charset=utf-8">
<meta name="robots" content="noindex,nofollow">
<title>[<% ident(); %>] Advanced: Adblock (DNS filtering)</title>
<link rel="stylesheet" type="text/css" href="tomato.css?r=@GIT_HASH@">
<% css(); %>
<script src="tomato.js?r=@GIT_HASH@"></script>
<script src="md5.js?r=@GIT_HASH@"></script>
<script>

//	<% nvram("adblock_enable,adblock_blacklist,adblock_blacklist_custom,adblock_whitelist,adblock_path,adblock_limit,adblock_logs,adblock_target,adblock_lazy,adblock_blocklog"); %>

var cprefix = 'advanced_adblock';
var adblockg = new TomatoGrid();
var listMeta = Object.create(null);
var pendingDelete, action, listRequest;
var cachedLimit = nvram.adblock_limit;
var statusPost = 'action=execute&command='+escapeCGI('/usr/sbin/adblock status-data 2>/dev/null');
var ref = new TomatoRefresh('shell.cgi', statusPost, 5, cprefix+'_refresh');

/* Return the script's cache key for a URL, including echo's newline. */
function listKey(url) {
	return hex_md5(unescape(encodeURIComponent(url.replace(/^[ \t]+/, '').replace(/_$/, '')+'\n'))).toLowerCase();
}

/* Return a display value in MiB without rounding small limits to zero. */
function toMiB(bytes) {
	if (!(bytes > 0 && bytes <= 2147483647)) return '';
	var mib = bytes / 1048576, rounded = +mib.toFixed(2);
	return rounded && rounded < 2048 ? String(rounded) : mib.toFixed(7);
}

/* Return the size cell for a saved URL, with cached details as plain text. */
function listCell(url) {
	var m = listMeta[listKey(url)];
	if (!m || !m.bytes) return '-';
	return '<span class="adblock-size" title="'+escapeHTML(m.info)+'">'+(m.bytes / 1048576 < 0.01 ? '&lt;0.01' : (m.bytes / 1048576).toFixed(2))+'<\/span>';
}

/* Keep the display column out of the three-field NVRAM record. */
adblockg.dataToView = function(data) {
	return [data[0] ? '&#x2b50;' : '', escapeHTML(data[1]), data[0] ? listCell(data[1]) : '-', escapeHTML(data[2])];
}

/* Supply the read-only column when editing a row. */
adblockg.dataToFieldValues = function(data) {
	var m = listMeta[listKey(data[1])];
	return [data[0], data[1], data[0] && m && m.bytes ? (m.bytes / 1048576).toFixed(2) : '-', data[2]];
}

/* Return the serializable values of a grid editor. */
adblockg.fieldValuesToData = function(row) {
	var f = fields.getAll(row);
	return [f[0].checked ? 1 : 0, f[1].value, f[2].value];
}

/* Check the URL and record delimiters before accepting a row. */
adblockg.verifyFields = function(row, quiet) {
	var f = fields.getAll(row);

	if (!v_nodelim(f[1], quiet, 'Blacklist URL', 1) || !v_nodelim(f[2], quiet, 'Description', 1)) return false;
	if (!/^https?:\/\/[^\s\/]+(?:\/\S*)?$/i.test(f[1].value)) {
		ferror.set(f[1], 'Enter an HTTP or HTTPS list URL without spaces.', quiet);
		return false;
	}
	return true;
}

/* Clear the add row and enable the next list by default. */
adblockg.resetNewEditor = function() {
	var f = fields.getAll(this.newEditor);
	ferror.clearAll(f);
	f[0].checked = true;
	f[1].value = f[2].value = '';
}

/* Load legacy three-field rows. A string "0" is truthy in a checkbox. */
adblockg.setup = function() {
	this.init('adblock-grid', '', 50, [
		{ type: 'checkbox', prefix: '<div class="centered">', suffix: '<\/div>' },
		{ type: 'text', maxlen: 130 },
		{ type: 'display' },
		{ type: 'text', maxlen: 40 }
	]);
	this.headerSet(['On','Blacklist URL','MiB','Description']);
	var s = nvram.adblock_blacklist.split('>');
	for (var i = 0; i < s.length; ++i) {
		var t = s[i].split('<');
		if (t.length == 3) this.insertData(-1, [t[0] == '1' ? 1 : 0, t[1], t[2]]);
	}
	this.showNewEditor();
	this.resetNewEditor();
}

/* Discard metadata from the previous configuration after a save or clear. */
function clearSizes() {
	listMeta = Object.create(null);
	for (var row of adblockg.tb.rows) {
		if (row._data) row.cells[2].textContent = '-';
	}
	E('list-msg').textContent = '';
}

/* Request list metadata only on demand. A cache miss can run wget. */
function listSizes() {
	if (listRequest || action || form.xhttp) return;
	E('list-info').disabled = true;
	listRequest = new XmlHttp();
	listRequest.onError = function() {
		listRequest = null;
		E('list-info').disabled = false;
		E('list-msg').textContent = 'Could not read list information.';
	}
	listRequest.onCompleted = function(text) {
		var next = Object.create(null), lines = decodeText(text).replace(/\r/g, '').split('\n');
		for (var i = 0; i < lines.length; ++i) {
			if (!lines[i]) continue;
			var p = lines[i].split('\t');
			if (p.length != 6 || !/^[a-f0-9]{32}$/.test(p[0]) || !/^\d+$/.test(p[1]) || !/^\d+$/.test(p[2])) invalidReply();
			var header = p[4].replace(/%0A/g, '\n').replace(/%0D/g, '').replace(/%09/g, '\t').replace(/%25/g, '%');
			var info = p[1]+' bytes';
			if (p[5]) info += '\n'+p[3]+'\n'+p[5]+' · '+p[2]+' lines';
			info += '\n'+header.split('\n').filter(function(line) { return /^\s*(HTTP\/|ETag:|Last-Modified:|Content-Type:|Content-Length:)/i.test(line); }).join('\n');
			next[p[0]] = { bytes: +p[1], info: info };
		}
		listMeta = next;
		var enabled = 0, shown = 0;
		for (var row of adblockg.tb.rows) {
			if (!row._data) continue;
			var cell = '-';
			if (row._data[0]) {
				++enabled;
				cell = listCell(row._data[1]);
				if (cell != '-') ++shown;
			}
			row.cells[2].innerHTML = cell;
		}
		listRequest = null;
		E('list-info').disabled = false;
		E('list-msg').textContent = !enabled ? 'No lists enabled.' : !shown ? 'No sizes available. Check saved URLs and run Update.' :
			(shown < enabled ? 'Sizes available for '+shown+' of '+enabled+' enabled lists. ' : '')+'Hover over a size for details.';
	}
	E('list-msg').textContent = 'Reading saved sources...';
	listRequest.post('shell.cgi', 'action=execute&command='+escapeCGI('/usr/sbin/adblock list-size 2>/dev/null'));
}

/* Defer the grid operation until the user chooses what to remove. */
function confirmDelete(row, done) {
	if (action || listRequest || form.xhttp) return;
	E('delete-msg').textContent = '';
	pendingDelete = { row: row, done: done, key: listKey(row._data[1]) };
	E('delete-list-name').textContent = row._data[2] || row._data[1];
	E('adblock-delete').showModal();
}

/* Use the current grid's delete paths for both toolbar and editor. */
adblockg.rpDel = function(e) {
	confirmDelete(PR(e), function() { TomatoGrid.prototype.rpDel.call(adblockg, e); });
}

/* Delete an edited row only after confirmation. */
adblockg.onDelete = function() {
	confirmDelete(this.source, function() { TomatoGrid.prototype.onDelete.call(adblockg); });
}

/* Clear cached files immediately. Row changes still require Save. */
function deleteChoice(mode) {
	if (action) return;
	var d = pendingDelete;
	if (mode == 'row') {
		d.done();
		E('adblock-delete').close();
		return;
	}
	if (!/^[a-f0-9]{32}$/.test(d.key)) return;
	runAction('list-size delete '+d.key, function(output) {
		if (output.trim() != 'ok') invalidReply();
		delete listMeta[d.key];
		d.row.cells[2].textContent = '-';
		if (mode == 'both') d.done();
		else if (adblockg.editor) adblockg.editor.cells[2].textContent = '-';
		E('adblock-delete').close();
	});
}

/* Read one complete status report. Require the fields used for decisions. */
function displayStatus(text) {
	var s = Object.create(null);
	for (var line of decodeText(text, 'cmdresult', 65536).split(/\r?\n/)) {
		if (!line) continue;
		var pos = line.indexOf('=');
		if (pos < 1 || line.slice(0, pos) in s) invalidReply();
		s[line.slice(0, pos)] = line.slice(pos+1);
	}
	var required = 'enabled dnsmasq mapped activity owner calls restarts restart_time memory_total_kb memory_used_kb memory_buffers memory_cache load block_state block_dest block_refs block_size '+
		'block_limit block_percent block_date last_warns last_errors last_runtime last_reason trace hold';
	for (var key of required.split(' ')) {
		if (!s[key]) invalidReply();
	}
	if (!(s.ver || s.version) || !/^(Enabled|Disabled)$/.test(s.enabled) || !/^(Online|Offline)$/.test(s.dnsmasq) || !/^(Yes|No)$/.test(s.mapped)) invalidReply();
	if (!/^(Loaded|Loading|Parked|Not loaded)$/.test(s.block_state) || !/^(Idle|Loading|Checking)$/.test(s.activity)) invalidReply();
	for (var field of ['memory_total_kb','memory_used_kb','memory_buffers','memory_cache','block_percent','last_warns','last_errors']) {
		if (!/^\d+$/.test(s[field])) invalidReply();
	}
	var total = +s.memory_total_kb, used = +s.memory_used_kb;
	if (!total || used > total) invalidReply();

	/* Update a badge using only fixed CSS classes and literal text. */
	function badge(id, label, good, warning) {
		E(id).textContent = label;
		E(id).className = 'adblock-badge '+(good ? 'ok' : (warning ? 'warn' : 'bad'));
	}

	badge('ab-enabled', s.enabled, s.enabled == 'Enabled', true);
	badge('ab-online', 'DNS '+s.dnsmasq, s.dnsmasq == 'Online');
	badge('ab-mapped', s.mapped == 'Yes' ? 'Configured' : 'Not configured', s.mapped == 'Yes', s.enabled == 'Disabled');
	badge('ab-state', s.block_state, s.block_state == 'Loaded', s.block_state != 'Not loaded' || s.enabled == 'Disabled');
	badge('ab-errors', 'Errors: '+s.last_errors, !+s.last_errors);
	badge('ab-warnings', 'Warnings: '+s.last_warns, !+s.last_warns, true);
	E('ab-version').textContent = s.ver || s.version;
	E('ab-activity').textContent = s.activity+(s.activity_info ? ' · '+s.activity_info : '')+' · Update hold: '+s.hold;
	E('ab-dns').textContent = 'Owner: '+s.owner+' · Restarts today: '+s.restarts+' · Last restart: '+s.restart_time;
	E('ab-run').textContent = 'Calls today: '+s.calls+' · Last run: '+s.last_runtime;
	E('ab-reason').textContent = s.last_reason;
	E('ab-memory').textContent = (used / 1024).toFixed(1)+' / '+(total / 1024).toFixed(1)+' MiB ('+(100 * used / total).toFixed(1)+'%) · Load: '+s.load;
	E('ab-memory-bar').value = used / total;
	E('ab-cache').textContent = 'Buffers: '+(+s.memory_buffers / 1024).toFixed(1)+' MiB · Cache: '+(+s.memory_cache / 1024).toFixed(1)+' MiB';
	E('ab-block').textContent = s.block_refs+' · '+s.block_size+' / '+s.block_limit+(s.block_limit == 'Auto' ? '' : ' ('+s.block_percent+'%)');
	E('ab-block-bar').value = Math.min(1, s.block_percent / 100);
	E('ab-block-bar').hidden = s.block_limit == 'Auto';
	E('ab-dest').textContent = s.block_dest+' · '+s.block_date;
	E('ab-trace').textContent = s.trace;
	E('ab-report').hidden = false;
	E('ab-error').textContent = '';
}

/* Keep the last complete report visible if a reply is malformed. */
ref.refresh = function(text) {
	try {
		displayStatus(text);
	}
	catch (ex) {
		E('ab-error').textContent = 'Invalid status reply. Displayed values may be stale.';
	}
}

/* Obtain a single report without starting a second refresh timer. */
function statusOnce() {
	if (ref.running) return;
	ref.once = 1;
	ref.start();
}

/* Run a fixed command or a validated cache key. Report the worker exit
 * status separately from HTTP success and release the lock on errors. */
function runAction(command, done) {
	if (action || form.xhttp || listRequest) return;
	if (!/^(start|stop|update|reset|clear|snapshot|enable|disable|list-size delete [a-f0-9]{32})$/.test(command)) return;
	if (command == 'clear' && !confirm('Clear Adblock files and restart dnsmasq?')) return;
	var deleting = command.indexOf('list-size') == 0;
	var msg = E(deleting ? 'delete-msg' : 'ab-action');
	if (deleting) E('adblock-delete').inert = true;
	msg.textContent = 'Working...';
	action = new XmlHttp();
	action.onError = function() {
		action = null;
		if (deleting) E('adblock-delete').inert = false;
		msg.textContent = 'Request failed. Check the Adblock status and system log.';
		statusOnce();
	}
	action.onCompleted = function(text) {
		var match = /^([\s\S]*)\nrc=(\d+)\s*$/.exec(decodeText(text));
		if (!match) invalidReply();
		action = null;
		if (deleting) E('adblock-delete').inert = false;
		if (match[2] != '0') {
			msg.textContent = 'Exit '+match[2]+'. Check the last run and system log.';
		}
		else {
			msg.textContent = '';
			if (done) done(match[1]);
			if (command == 'clear') clearSizes();
			if (command == 'snapshot') {
				var path = /\/tmp\/adblock-ops\/adblock\.snapshot\.\d+/.exec(match[1]);
				if (!path) invalidReply();
				msg.textContent = 'Snapshot: '+path[0];
			}
			if (command == 'enable' || command == 'disable') E('_f_adblock_enable').checked = command == 'enable';
			if (command == 'reset') cachedLimit = E('_f_adblock_limit').value = '';
		}
		statusOnce();
	}
	action.post('shell.cgi', 'action=execute&command='+escapeCGI('/usr/sbin/adblock '+command+'; printf "\\nrc=%s\\n" "$?"'));
}

/* Validate the active reply, path and optional byte limit before Save. */
function verifyFields(focused, quiet) {
	var custom = E('_f_adblock_target').value == '3', ip = E('_f_adblock_target_custom');
	var limit = E('_f_adblock_limit'), bytes = Math.round(limit.value * 1048576);
	elem.display(ip, custom);
	ip.disabled = !custom;
	ferror.clear(ip);
	if (custom && (!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip.value) || fixIP(ip.value) != ip.value)) {
		ferror.set(ip, 'Enter a valid IPv4 address in dotted decimal notation.', quiet);
		return false;
	}
	if (limit.value && (!/^\d*\.?\d+$/.test(limit.value) || bytes < 1 || bytes > 2147483647)) {
		ferror.set(limit, 'Enter a positive size below 2048 MiB or leave blank for automatic sizing.', quiet);
		return false;
	}
	ferror.clear(limit);
	return v_path('_f_adblock_path', quiet, false);
}

/* Check the encoded NVRAM size, then submit one serialized apply request. */
function save() {
	if (action || form.xhttp || listRequest) return;
	if (adblockg.isEditing() || fields.getAll(adblockg.newEditor).slice(1).some(function(f) { return f.value.trim(); })) {
		alert('Finish editing the list or clear the new URL before saving.');
		return;
	}
	if (!verifyFields(null, false)) return;
	var fom = E('t_fom'), blacklist = '';
	for (var row of adblockg.getAllData()) blacklist += row.join('<')+'>';
	for (var value of [blacklist, fom.adblock_whitelist.value, fom.adblock_blacklist_custom.value]) {
		if (new Blob([value]).size > 4096) {
			alert('Each list must fit in 4096 bytes. Use an external file for longer domain lists.');
			return;
		}
	}
	fom.adblock_enable.value = fom.f_adblock_enable.checked ? 1 : 0;
	fom.adblock_logs.value = fom.f_adblock_logs.value;
	fom.adblock_blocklog.value = fom.f_adblock_blocklog.checked ? 1 : 0;
	/* Preserve exact byte counts when the rounded display was not edited. */
	var limit = fom.f_adblock_limit.value;
	fom.adblock_limit.value = limit ? (limit == toMiB(cachedLimit) ? cachedLimit : Math.round(limit * 1048576)) : '';
	fom.adblock_path.value = fom.f_adblock_path.value.trim().replace(/\/+$/, '');
	fom.adblock_target.value = fom.f_adblock_target.value == '3' ? '3,'+fom.f_adblock_target_custom.value : fom.f_adblock_target.value;
	fom.adblock_blacklist.value = blacklist;
	form.submit(fom, 1);
}

/* Refresh after the standard form helper has completed its save cycle. */
function submit_complete() {
	clearSizes();
	statusOnce();
}

/* Sort rules by reversed labels. Leave paths and disabled entries intact. */
function sortDomains(id) {
	var e = E(id), tokens = e.value.split(/(\s+)/), rules = [];
	for (var token of tokens) {
		if (token && !/^[\s#!\/]/.test(token)) rules.push(token);
	}

	/* Return the comparison key without changing the saved prefix. */
	function key(rule) {
		return rule.replace(/^[+%]?(?:\*?\.)?/, '').toLowerCase().split('.').reverse().join('.');
	}

	rules.sort(function(a, b) { return key(a).localeCompare(key(b)); });
	var i = 0;
	e.value = tokens.map(function(t) { return t && !/^[\s#!\/]/.test(t) ? rules[i++] : t; }).join('');
}

/* Build editors and synchronize the custom target before first paint. */
function earlyInit() {
	E('_f_adblock_lazy').disabled = true;
	E('sesdiv_notes').style.display = 'none';
	adblockg.setup();
	verifyFields(null, true);
	insOvl();
}

/* Restore the user's refresh interval and fetch the initial status once. */
function init() {
	E('adblock-delete').oncancel = function(e) { if (action) e.preventDefault(); }
	if (cookie.get(cprefix+'_notes_vis') == '1') toggleVisibility(cprefix, 'notes');
	adblockg.recolor();
	ref.initPage(1);
	statusOnce();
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
<td id="content" class="adblock-v3">
<div id="ident"><% ident(); %> | <script>wikiLink();</script></div>

<!-- / / / -->

<input type="hidden" name="_nextpage" value="advanced-adblock.asp">
<input type="hidden" name="_service" value="adblock-restart">
<input type="hidden" name="adblock_enable">
<input type="hidden" name="adblock_logs">
<input type="hidden" name="adblock_path">
<input type="hidden" name="adblock_limit">
<input type="hidden" name="adblock_blacklist">
<input type="hidden" name="adblock_target">
<input type="hidden" name="adblock_blocklog">

<!-- / / / -->

<div class="section-title">Adblock (DNS filtering) - Settings</div>
<div class="section">
	<script>
		createFieldTable('', [
			{ title: 'Enable', name: 'f_adblock_enable', type: 'checkbox', value: nvram.adblock_enable == '1' },
			{ title: 'Max Log Level', indent: 2, name: 'f_adblock_logs', type: 'select',
				options: [[0,'Only Basic'],[3,'3 Error (default)'],[4,'4 Warning'],[5,'5 Notification'],[6,'6 Info'],[7,'7 Debug + trace mode']], value: nvram.adblock_logs || '3' },
			{ title: 'Blockfile size limit', indent: 2, name: 'f_adblock_limit', type: 'text', placeholder: 'empty = reset', maxlen: 32, size: 15,
				suffix: '&nbsp;<small>MiB<\/small>', value: toMiB(nvram.adblock_limit) },
			{ title: 'Custom path (optional)', indent: 2, name: 'f_adblock_path', type: 'text', placeholder: 'empty = RAM', maxlen: 64, size: 15,
				suffix: '<small>/adblock/<\/small>', value: nvram.adblock_path },
			{ title: 'Blocked DNS reply', indent: 2, multi: [
				{ name: 'f_adblock_target', type: 'select', options: [['0','NXDOMAIN (default)'],['1','0.0.0.0'],['2','127.0.0.1'],['3','Custom IPv4']], value: (nvram.adblock_target || '0').split(',')[0] },
				{ name: 'f_adblock_target_custom', type: 'text', maxlen: 15, size: 17, value: (nvram.adblock_target || '').split(',')[1] || '' }
			] },
			{ title: 'Log blocked queries', indent: 2, name: 'f_adblock_blocklog', type: 'checkbox', value: nvram.adblock_blocklog == '1' },
			{ title: 'Lazy loading', indent: 2, name: 'f_adblock_lazy', type: 'checkbox', value: nvram.adblock_lazy == '1', suffix: '&nbsp;<small>Compatibility only. Lists are validated on reload.<\/small>' }
		]);
	</script>
</div>

<!-- / / / -->

<div class="section-title">Domain blacklist URLs & Group-of-lists</div>
<div class="section">
	<div class="tomato-grid" id="adblock-grid"></div>
	<input type="button" value="Check list sizes" id="list-info" onclick="listSizes()">
	<span id="list-msg" role="status"></span>
</div>

<!-- / / / -->

<div class="section-title">Domain blacklist custom</div>
<input type="button" value="Sort domains backward a-z ↓" onclick="sortDomains('domain-blacklist')" id="sort-button-blacklist" class="adblock-sort">
<div class="section">
	<script>
		createFieldTable('', [
			{ title: 'Enter domains or absolute file paths.<br>'+
				'<b>domain.com<\/b> and <b>.domain.com<\/b> block the domain and its subdomains. <b>*.domain.com<\/b> blocks subdomains only.<br>'+
				'Use <b>+<\/b> to prune redundant subdomains.<br>Prepend <b>#<\/b> to comment.',
				name: 'adblock_blacklist_custom', type: 'textarea',
				placeholder: 'baddomain.com&#10;/mnt/usb/list-of-bad-domains.list&#10;+prune-subdomains.com',
				value: nvram.adblock_blacklist_custom, id: 'domain-blacklist' }
		]);
	</script>
</div>

<!-- / / / -->

<div class="section-title">Domain whitelist</div>
<input type="button" value="Sort domains backward a-z ↓" onclick="sortDomains('domain-whitelist')" id="sort-button-whitelist" class="adblock-sort">
<div class="section">
	<script>
		createFieldTable('', [
			{ title: 'Enter domains or absolute file paths.<br>'+
				'<b>domain.com<\/b> allows the exact domain, <b>.domain.com<\/b> allows the domain and subdomains, and <b>*.domain.com<\/b> allows subdomains only.<br>'+
				'Legacy <b>%<\/b> entries are treated like plain allows. Prepend <b>#<\/b> to comment.',
				name: 'adblock_whitelist', type: 'textarea',
				placeholder: 'gooddomain.com&#10;.gooddomain.com&#10;*.subonly-gooddomain.com&#10;/mnt/usb/list-of-good-domains.list',
				value: nvram.adblock_whitelist, id: 'domain-whitelist' }
		]);
	</script>
</div>

<!-- / / / -->

<div class="section-title">Adblock Controls / Status</div>
<div class="section">
	<div id="ab-panel">
		<div id="ab-buttons">
			<input type="button" value="Load" id="adblock-start" onclick="runAction('start')">
			<input type="button" value="Unload" id="adblock-stop" onclick="runAction('stop')">
			<input type="button" value="Update" id="adblock-update" onclick="runAction('update')">
			<input type="button" value="Reset limit" id="adblock-reset" onclick="runAction('reset')">
			<input type="button" value="Clear all files" id="adblock-clear" onclick="runAction('clear')">
			<input type="button" value="Snapshot" id="adblock-snapshot" onclick="runAction('snapshot')">
			<input type="button" value="Enable only" id="adblock-enable" onclick="runAction('enable')">
			<input type="button" value="Disable only" id="adblock-disable" onclick="runAction('disable')">
		</div>
		<div id="ab-results" aria-live="polite">
			<div id="ab-error">Reading status...</div>
			<div id="ab-action"></div>
			<div id="ab-report" hidden>
				<div id="ab-badges"><span id="ab-enabled"></span><span id="ab-online"></span><span id="ab-mapped"></span><span id="ab-state"></span></div>
				<table>
					<tr><th>Version</th><td id="ab-version"></td></tr>
					<tr><th>Activity</th><td id="ab-activity"></td></tr>
					<tr><th>dnsmasq</th><td id="ab-dns"></td></tr>
					<tr><th>Adblock</th><td>
						<div id="ab-run"></div>
						<span id="ab-errors"></span><span id="ab-warnings"></span><span id="ab-reason"></span>
					</td></tr>
					<tr><th>Memory</th><td>
						<div id="ab-memory"></div>
						<progress id="ab-memory-bar" aria-label="Memory used"></progress>
						<div id="ab-cache"></div>
					</td></tr>
					<tr><th>Blockfile</th><td>
						<div id="ab-block"></div>
						<progress id="ab-block-bar" aria-label="Blockfile limit used"></progress>
						<div id="ab-dest"></div>
					</td></tr>
					<tr><th>Trace</th><td id="ab-trace"></td></tr>
				</table>
			</div>
		</div>
	</div>
	<div id="adblock-controls"><script>genStdRefresh(1,5,'ref.toggle()')</script></div>
</div>

<!-- / / / -->

<script>writeToggleSectionTitle('Notes', 'notes');</script>
<div class="section" id="sesdiv_notes">
	<ul>
		<li><a href="https://wiki.freshtomato.org/doku.php/adblock_dns_filtering" class="new_window">Tested lists and Adblock documentation</a></li>
		<li><b>Save</b> applies the settings. Enable also starts filtering at boot and schedules daily updates. Internal DNS must be enabled.</li>
		<li><b>Load</b> can reuse parked lists. <b>Unload</b> parks them. <b>Update</b> checks saved sources. Unchanged lists may be held for 30 minutes.</li>
		<li><b>Enable only / Disable only</b> changes the saved enable flag without loading or unloading files. Controls act on saved settings.</li>
		<li><b>Blockfile size limit</b> uses MiB (1,048,576 bytes). Leave blank to calculate it at the next run. Add lists gradually and check free RAM during updates.</li>
		<li><b>Custom path</b> keeps downloaded lists on external storage. Use an absolute path outside the managed adblock directory for your own files.</li>
		<li><b>List sizes</b> checks saved, enabled URLs. In RAM mode the last update supplies sizes. Missing sizes may require a server request. Deleting files is immediate. Removing a URL requires Save.</li>
		<li><b>Rules</b> use the most specific matching domain. An allow wins a tie. Use one entry per line and prefix individual entries with # to disable them.</li>
		<li><b>Lazy loading</b> is retained for compatibility. dnsmasq validates the files on reload. Logging matches can generate substantial DNS logs.</li>
		<li><b>Snapshot</b> writes diagnostics to /tmp/adblock-ops. Review snapshots and debug traces for private information before sharing them.</li>
	</ul>
</div>

<!-- / / / -->

<script>writeFooter();</script>
</td></tr>
</table>
</form>

<dialog id="adblock-delete">
	<b>Remove <span id="delete-list-name"></span>?</b>
	<p>Files are cleared immediately. Save to remove the URL permanently.</p>
	<div id="delete-msg"></div>
	<input type="button" value="Files &amp; URL" onclick="deleteChoice('both')">
	<input type="button" value="Files only" onclick="deleteChoice('files')">
	<input type="button" value="URL only" onclick="deleteChoice('row')">
	<input type="button" value="Cancel" onclick="this.parentNode.close()" autofocus>
</dialog>
<script>earlyInit();</script>
</body>
</html>
