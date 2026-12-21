# HTTP server and CGI

## Request handling

- Trace the matching handler entry, input callback, authentication, request ID check and output callback. Check aliases and alternate request methods.
- Preserve existing authentication and http_id verification. Verify that a missing or invalid ID prevents side effects on protected paths.
- Validate on the server before saving settings or triggering services. Check lengths, numeric bounds, delimiters, allowed values and cross-field dependencies.
- Distinguish omitted fields from explicit empty values. Account for disabled form controls and builds without the feature.
- Restrict service actions and redirect targets to supported values. Prefer existing argument-based execution helpers over interpolating input into shell commands.

## Output and compatibility

- Match encoding to the destination. A JavaScript string inside HTML needs protection at both parsing layers. Check the actual helper implementation.
- Keep response names, types and escaping compatible with the consuming page and its decoder. Review shared status endpoints for payload size and polling cost.
- Export only required settings and status data. Keep secrets out of diagnostics and error responses.
- Check valid and invalid requests, failed saves, special characters, stale sessions and feature-disabled builds where relevant. Ensure failures leave settings and running services consistent.
