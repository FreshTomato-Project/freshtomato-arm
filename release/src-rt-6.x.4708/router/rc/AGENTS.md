# Service control and networking

## Networking and router reliability

- Router stability and connectivity take precedence over convenience.
- Consider WAN reconnects, interface changes, DHCP renewals and changing IP addresses.
- Consider MultiWAN, failover and load-balancing behaviour where relevant.
- Do not assume that WAN is always WAN0 or that interface names are fixed.
- Consider IPv4 and IPv6 compatibility where applicable.
- Account for packet loss, latency, temporary DNS failure and unavailable remote services.
- Avoid indefinite blocking, uncontrolled retry loops and unnecessary polling.
- Prefer event-driven mechanisms over continuous polling where practical.
- Consider race conditions during service startup, shutdown and restart.
- Ensure operations are idempotent where appropriate.
- Preserve existing firewall, routing and security behaviour unless explicitly requested otherwise.
- Avoid modifications that could unexpectedly interrupt administrative access or internet connectivity.

## Lifecycle and ownership

- Distinguish current NVRAM settings from the state installed at startup. If settings can change while running, retain enough runtime information to undo the original actions.
- Scope routes, rules, marks, firewall chains, files and processes to the correct service instance. Avoid flushing shared resources.
- Reverse dependent operations in a safe order. Roll back partial startup, tolerate already absent resources and report genuine failures.
- Use existing service dispatch and locking conventions. Avoid recursive restarts, waiting on the current process or inheriting locks in long-lived children.
- Prefer a targeted reload when supported. Restart only affected services and only when their effective configuration changes.

## Checks

- Test repeated start and stop, a failed start, a configuration change before stop and a firewall rebuild where applicable. Compare remaining state with the baseline.
- For routing changes, check actual interface mappings, WAN failover and recovery, DHCP renewal without restart, VPN policy routing and DNS selection as relevant. Distinguish firewall rules from existing connection tracking state.
