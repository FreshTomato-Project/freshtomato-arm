#!/usr/bin/env node
'use strict';

// Parse browser scripts without executing them or evaluating server-side ASP.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const os = require('node:os');
const { execFileSync } = require('node:child_process');
const root = path.resolve(__dirname, '../..');
let failures = 0;

// Compile a classic script with a line offset into its containing page.
function parse(code, name, offset) {
	try {
		new vm.Script(code, { filename: name, lineOffset: offset });
	}
	catch (error) {
		console.error(error.stack.split('\n').slice(0, 5).map(line => line.slice(0, 240)).join('\n'));
		failures++;
	}
}

// Replace ASP output with a neutral value while retaining source line numbers.
function mask(text) {
	return text.replace(/<%[\s\S]*?%>/g, tag => (/^<%\s*anonupdate\s*\(/.test(tag) ? ';' : '0') + tag.replace(/[^\n]/g, ''));
}

// Check stand-alone JS and inline scripts in the installed GUI.
function check(dir, profile) {
	let scripts = 0, blocks = 0;
	for (const file of fs.readdirSync(dir).sort()) {
		if (!/\.(js|jsx|asp|html|svg)$/i.test(file)) continue;
		const name = profile + '/' + file;
		const raw = fs.readFileSync(path.join(dir, file), 'utf8');
		if (raw.split('<%').length !== raw.split('%>').length) {
			console.error(name + ': unbalanced ASP delimiters');
			failures++;
		}
		const text = mask(raw);
		if (/\.jsx?$/i.test(file)) {
			parse(text, name, 0);
			scripts++;
			continue;
		}
		const tags = /<script\b[^>]*>/gi;
		const end = /<\/script\s*>/gi;
		let start;
		while ((start = tags.exec(text))) {
			if (file.endsWith('.svg') && /\/\s*>$/.test(start[0])) continue;
			end.lastIndex = tags.lastIndex;
			const close = end.exec(text);
			const line = text.slice(0, tags.lastIndex).split('\n').length;
			if (!close) {
				console.error(name + ':' + line + ': missing </script>');
				failures++;
				break;
			}
			const body = text.slice(tags.lastIndex, close.index).replace(/^\s*<!\[CDATA\[|\]\]>\s*$/g, s => s.replace(/[^\n]/g, ' '));
			tags.lastIndex = end.lastIndex;
			if (!body.trim()) continue;
			parse(body, name, line - 1);
			blocks++;
		}
	}
	if (!scripts || !blocks) throw new Error(profile + ': incomplete GUI');
	console.log(profile + ': ' + scripts + ' JS/JSX files, ' + blocks + ' inline scripts');
}

// Run the install filters and comment removal, stopping before the minifiers.
function install(work, profile, flags) {
	const dest = path.join(work, profile);
	const args = ['-s', 'install', 'TOP=' + work, 'INSTALLDIR=' + dest, 'GIT_HASH=0000000', 'OPENSSLDIR=openssl', ...flags];
	execFileSync('make', args, { cwd: path.join(work, 'www'), env: { PATH: process.env.PATH, LC_ALL: 'C' }, stdio: 'inherit' });
	check(path.join(dest, 'www'), profile);
}

// Stage only top-level GUI assets. Profiles exercise filters, not firmware builds.
function main() {
	const trees = ['src', 'src-rt-6.x.4708'].filter(tree => fs.existsSync(path.join(root, 'release', tree, 'router/www/Makefile')));
	if (trees.length !== 1) throw new Error('Expected one router/www tree');
	const arm = trees[0] !== 'src';
	const source = path.join(root, 'release', trees[0], 'router/www');
	const work = fs.mkdtempSync(path.join(os.tmpdir(), 'ft-www-'));
	try {
		const dir = path.join(work, 'www');
		fs.mkdirSync(dir);
		fs.writeFileSync(path.join(work, 'common.mak'), '');
		for (const entry of fs.readdirSync(source, { withFileTypes: true })) {
			if (entry.isFile()) fs.copyFileSync(path.join(source, entry.name), path.join(dir, entry.name));
		}
		const file = path.join(dir, 'Makefile');
		const recipe = fs.readFileSync(file, 'utf8');
		const stop = recipe.indexOf('# compress JAVASCRIPT files');
		if (stop < 0 || !recipe.slice(0, stop).includes('remcoms2.sh')) throw new Error('Review www/Makefile filter boundaries');
		fs.writeFileSync(file, recipe.slice(0, stop));
		const platform = arm ? ['TCONFIG_BCMARM=y', 'TCONFIG_RTNPLUS=y', 'CONFIG_BCMWL6=y', 'CONFIG_BCMWL6A=y'] : [];
		const features = 'USB USB_EXTRAS IPV6 HTTPS OPENVPN WIREGUARD STUBBY DNSCRYPT DNSSEC ADBLOCK ADVPING FTP SAMBASRV MEDIA_SERVER UPNP BT NGINX TOR BBT MDNS NFS PPTPD TINC QRCODE PROXY SNMP IPERF CIFS JFFS2 UPNP TERMLIB ADVTHEMES';
		install(work, 'small', [...platform, 'TCONFIG_OPTIMIZE_SIZE=y', 'TCONFIG_OPTIMIZE_SIZE_MORE=y']);
		fs.mkdirSync(path.join(work, 'openssl/crypto/aes'), { recursive: true });
		const full = features.split(' ').map(key => 'TCONFIG_' + key + '=y');
		install(work, 'full', [...platform, ...full, ...(arm ? ['TCONFIG_CTRLD=y', 'TCONFIG_BCM7=y'] : ['TCONFIG_MIPSR2=y', 'TCONFIG_RTNPLUS=y'])]);
		if (arm)
			install(work, 'sdk714', [...platform, ...full, 'TCONFIG_BCM7=y', 'TCONFIG_BCM714=y', 'TCONFIG_BCMBSD=y', 'TCONFIG_ROAM=y']);
		else
			install(work, 'rtac', [...full, 'TCONFIG_MIPSR2=y', 'TCONFIG_RTNPLUS=y', 'CONFIG_BCMWL6=y']);
	}
	finally {
		fs.rmSync(work, { recursive: true, force: true });
	}
	if (failures) process.exitCode = 1;
}

main();
