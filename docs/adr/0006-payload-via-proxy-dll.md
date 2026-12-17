# Payload loaded through a proxy DLL in the Client copy

The Payload enters the Client through a proxy DLL placed in the per-account Client copy (never the original install) and preferred over the system one with `WINEDLLOVERRIDES`; it forwards every export to the real DLL and starts the Payload. This makes the Payload load with every Client start, which the 24h supervision loop relies on, and gives access from the earliest moment of the process. Candidate: `VERSION.dll` (imported by `ELEMENTCLIENT.EXE` build 2457, small export surface); final pick happens at implementation.

## Considered Options

- Runtime injector (remote thread from a Windows helper under the same Wine prefix): allows reinjecting without restarting the Client, but is less reliable under Wine and needs an extra step per start. Not planned; revisit only if the restart cycle slows development.
