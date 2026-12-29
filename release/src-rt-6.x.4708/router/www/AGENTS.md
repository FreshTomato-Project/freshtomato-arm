# FreshTomato web interface

Apply the root and router instructions. Check the matching httpd handler when changing a form or response format.

## New ASP pages

- Follow the extended ASP template in DEVELOPING.md. Start with <!DOCTYPE html> and a multiline HTML comment containing the filename, purpose, a short description of user actions, FreshTomato GUI, copyright and project URL. Author credit is optional.
- Keep <!-- and --> on separate lines by themselves for removal by www/Makefile. Preserve applicable notices. Exclude fragments and data endpoints.

## Choose a model

- Inspect a comparable page and the relevant parts of tomato.js, wireless.js for Wi-Fi and any page-specific includes. Verify helper signatures in this branch.
- Use basic-ident.asp as a model for simple settings forms. Use an existing status, tool, grid or popup page for the corresponding workflow.
- Preserve asset cache keys, theme loading, navi(), page identity, writeFooter() and insOvl() where applicable. Register menu entries under the appropriate feature guards. Internal endpoints and popups may need no menu entry.
- Keep page-specific logic local. Extend shared helpers for genuine reuse. Avoid extra globals, external libraries, CDNs, remote fonts and new build dependencies.
- Match the existing JavaScript style and maintain Firefox ESR 115 compatibility. Avoid javascript:void(0) links. Use the existing action controls and event conventions.

## Forms and validation

- Prefer createFieldTable() for standard fields. Check descriptor handling for name, rid, hidden, ignore and null spacer rows. Hiding a row does not disable submission or remove its code from the image.
- Reuse E(), fields and elem helpers. Use W() only during document construction with trusted markup. Prefer text nodes for plain dynamic values.
- Reuse peekaboo() where appropriate. Export only required NVRAM keys through ASP directives. Keep secrets out of logs, cookies and URLs.
- On editable forms, follow the verifyFields(focused, quiet) convention. Initialise dependent controls quietly and validate before saving. Keep visibility and enabled state consistent even when a field is invalid.
- Prefer matching v_* validators and ferror feedback. Check accepted ranges, empty values and normalisation before reuse. Add focused validation when no existing helper covers the actual format.
- Verify the same constraints on the server. Check how disabled, unchecked, hidden and omitted fields are serialised, including hidden inputs used to preserve or clear values.
- For standard settings forms, follow the tomato.cgi and form.submit() flow. Choose async mode, _nextpage, _service and commit behaviour from the actual backend and affected services. Never copy a wildcard restart by default.
- Preserve request ID handling for custom actions. Use the appropriate form helper and check the response before presenting success.

## Data and refresh

- Match XmlHttp or TomatoRefresh to the endpoint and existing lifecycle. Reuse standard refresh controls and TomatoTimer where appropriate. Avoid overlapping requests, duplicate timers and unnecessary polling.
- Inspect the producer before choosing a decoder. For assignment responses, use decodeData() with expected names and types, decodeArray() for a named array or decodeText() for a named quoted string where supported.
- decodeString() handles escaped string contents. invalidReply() throws. Handle malformed replies through the page's error path and avoid partially updating visible state.
- Never evaluate a response as executable code. Preserve compatibility with shared consumers of isup.jsx and status-data.jsx. Check both the initial render and subsequent refreshes.
- Encode dynamic values for their actual context, including HTML text, attributes, JavaScript strings and URL components. Check whether a field renderer already escapes its input.

## Layout and interaction

- Prefer TomatoGrid for editable lists. Reuse its editing, validation, sorting and serialisation hooks. Follow neighbouring patterns for read-only tables.
- Reuse existing tabs, collapsible sections, notices, formatting helpers and page-prefixed cookies for non-sensitive preferences.
- Follow existing labels and section structure. Reuse tomato.css classes, theme colours and icons. Keep narrowly scoped styles local where that matches similar pages. Check supported themes.
- Use the existing port, WAN and wireless mapping helpers. Distinguish runtime capabilities from build-time exclusions.

## Verification

- Inspect www/Makefile for marker removal, substitutions and minification. Verify installed ASP, JS and JSX with features enabled and disabled. Check for broken expressions, orphaned branches and references to removed helpers.
- Check empty and legacy settings, validation failures, save and reload, service actions and refresh errors as applicable. Test with fresh assets when diagnosing cache-sensitive changes.
- Report the reference page, relevant helpers and checks performed. Separate syntax checks from browser tests. When size matters, distinguish source byte counts from installed assets and compressed image measurements.
