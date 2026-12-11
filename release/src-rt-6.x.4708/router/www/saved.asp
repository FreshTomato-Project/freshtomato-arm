<!DOCTYPE html>
<html lang="en-GB">
<head>
<meta http-equiv="content-type" content="text/html;charset=utf-8">
<meta name="robots" content="noindex,nofollow">
<title>[<% ident(); %>] Please Wait...</title>
<link rel="stylesheet" type="text/css" href="tomato.css?r=@GIT_HASH@">
<% css(); %>
<script src="tomato.js?r=@GIT_HASH@"></script>
<script>

//	<% nvram(''); %>

var elapsed = 0;
var wait = parseInt('0<% cgi_get('_nextwait'); %>', 10);
if (isNaN(wait)) wait = 5;
var clock, l2, spun = 1;
var vlanApply = <% vlan_pending(); %>;
var vlanReady = false;

var ref = new TomatoRefresh('httpd.jsx', '', 1);

ref.refresh = function(text) {
	isup = {};
	try {
		eval(text);
	}
	catch (ex) {
		isup = {};
	}
	if (isup.httpd)
		wait = 0;
}

function pollVlan() {
	if (vlanReady) return;
	var xhr = new XMLHttpRequest();
	var timeout = setTimeout(function() { xhr.abort(); }, 4000);
	xhr.onreadystatechange = function() {
		if (xhr.readyState == 4) {
			clearTimeout(timeout);
			if (!vlanReady && xhr.status == 200 && (xhr.getResponseHeader('Server') || '').toLowerCase() == 'httpd') {
				vlanReady = true;
				go();
			}
		}
	};
	try {
		xhr.open('GET', 'spin.svg?vlan_check=' + new Date().getTime(), true);
		xhr.send(null);
	}
	catch (ex) { clearTimeout(timeout); }
	setTimeout(pollVlan, 1000);
}

function tick() {
	clock.innerHTML = elapsed++;
	setTimeout(tick, 1000);
}

function redirectTick() {
	clock.innerHTML = elapsed++;
	if (wait-- > 0)
		setTimeout(redirectTick, 1000);
	else
		go();
}

function setSpin(x) {
	l2.style.display = (x ? 'inline-block' : 'none');
	spun = x;
}

function go() {
	var page = '<% cgi_get('_nextpage'); %>';
	var access = /^https?:\/\/(\[[^\]]+\]|[^:/]+)(?::\d+)?\/admin-access\.asp$/.exec(page);

	/* admin-access can change the protocol or port, or disable the GUI */
	if (!/^\/?[a-z0-9_-]+\.asp$/.test(page) && page != 'about:blank' && !(access && access[1] == location.hostname))
		page = 'status-overview.asp';

	clock.style.display = 'none';
	window.location.replace(page);
}

function init() {
	clock = E('sptime');
	l2 = E('l2');

	if (vlanApply) {
		if (useAjax()) {
			E('vlan-wait').style.display = 'block';
			clock = E('vlan-time');
			tick();
			setTimeout(pollVlan, 2000);
		}
		else
			E('l1').style.display = 'block';
		return;
	}
	if (wait > 0) {
		l2.style.display = 'inline-block';
		clock.style.display = 'inline';
		E('spin').style.display = 'inline-block';
		redirectTick();
		if (!spun) setSpin(0);
	}
	else {
		l1 = E('l1');
		l1.style.display = 'block';
	}
	ref.initPage(1000, 1);
}
</script>
</head>

<body onload="init()">
<div class="tomato-grid container-div">
	<div class="wrapper1">
		<div class="wrapper2">
			<div class="info-centered">
				<form>
					<div id="l1" style="display:none"><b>Changes Saved... </b> <input type="button" value="Continue" onclick="go()"></div>
					<div id="vlan-wait" style="display:none">Applying VLAN settings.<br>Please wait... &nbsp;<img style="vertical-align:middle;margin:0 4px" alt="" src="spin.svg" srcset="data:image/svg+xml,%3Csvg%20xmlns%3D%22http%3A%2F%2Fwww.w3.org%2F2000%2Fsvg%22%20viewBox%3D%220%200%2016%2016%22%20width%3D%2216px%22%20height%3D%2216px%22%3E%3Ccircle%20cx%3D%228%22%20cy%3D%228%22%20r%3D%226%22%20stroke%3D%22%23000%22%20stroke-width%3D%224.0%22%20fill%3D%22none%22%20stroke-linecap%3D%22round%22%3E%3CanimateTransform%20attributeName%3D%22transform%22%20type%3D%22rotate%22%20from%3D%22-90%208%208%22%20to%3D%22270%208%208%22%20dur%3D%221s%22%20repeatCount%3D%22indefinite%22%20%2F%3E%3Canimate%20attributeName%3D%22stroke-dasharray%22%20values%3D%225.7%2C32.0%3B%2012.35%2C25.35%3B%2019%2C18.5%3B%2012.35%2C25.35%3B%205.7%2C32.0%22%20keyTimes%3D%220%3B%200.25%3B%200.5%3B%200.75%3B%201%22%20dur%3D%221s%22%20repeatCount%3D%22indefinite%22%20%2F%3E%3C%2Fcircle%3E%3Ccircle%20cx%3D%228%22%20cy%3D%228%22%20r%3D%226%22%20stroke-width%3D%223.0%22%20fill%3D%22none%22%20stroke-linecap%3D%22round%22%3E%3CanimateTransform%20attributeName%3D%22transform%22%20type%3D%22rotate%22%20from%3D%22-90%208%208%22%20to%3D%22270%208%208%22%20dur%3D%221s%22%20repeatCount%3D%22indefinite%22%20%2F%3E%3Canimate%20attributeName%3D%22stroke-dasharray%22%20values%3D%225.7%2C32.0%3B%2012.35%2C25.35%3B%2019%2C18.5%3B%2012.35%2C25.35%3B%205.7%2C32.0%22%20keyTimes%3D%220%3B%200.25%3B%200.5%3B%200.75%3B%201%22%20dur%3D%221s%22%20repeatCount%3D%22indefinite%22%20%2F%3E%3Canimate%20attributeName%3D%22stroke%22%20values%3D%22%23AA1512%3B%20%23E55F1F%3B%20%23FFC300%3B%20%23E55F1F%3B%20%23AA1512%22%20keyTimes%3D%220%3B%200.25%3B%200.5%3B%200.75%3B%201%22%20dur%3D%221s%22%20repeatCount%3D%22indefinite%22%20%2F%3E%3C%2Fcircle%3E%3C%2Fsvg%3E"> <span id="vlan-time">0</span>s</div>
					<div id="l2" style="display:none"><b>Please Wait... </b> &nbsp;<div id="sptime"></div> &nbsp;<img src="spin.svg" alt="" id="spin"></div>
				</form>
			</div>
		</div>
	</div>
</div>
</body>
</html>
