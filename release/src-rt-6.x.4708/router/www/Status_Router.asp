<!DOCTYPE html>
<!--
	Status_Router.asp: WAN IP address

	Display the primary WAN address on a minimal status page.

	FreshTomato GUI
	https://freshtomato.org/

	Added by pedro in 2021 for ddclient.
	ARM: 06a0c191e76f  MIPS: 380c98c5136a
-->
<html lang="en-GB">
<head>
<meta http-equiv="content-type" content="text/html;charset=utf-8">
<meta name="robots" content="noindex,nofollow">
<title>[<% ident(); %>] IP Address</title>
</head>
<body>
IP Address:<% nv("wan_ipaddr"); %>
</body>
</html>
