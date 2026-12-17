# Decisions in the Daemon, executors in the Client

Route/Gathering and Challenge logic moved out of the Lua Bridge into the C++ Daemon. The Daemon
observes the Client through memory (position, action manager, Mine table) and EC.log, decides,
and sends primitive commands (`moveto`, `gather`, `stop`, `settext`, `command`) through an
`ActionExecutor`. In 0.1 the executor is the Lua Bridge (files); in 0.2 the Payload (TCP)
implements the same interface, so no feature changes when the Bridge goes away.

Gathering success is decided from memory — gather action seen in the action manager and the
Mine vanished within 6 m — not from what the Client's Lua API reports (`HaveAction` sticks,
`MatterCanPickup` returned false for valid Mines).

## Consequences

- Every behaviour is unit-testable in C++ with a synthetic memory image and fake executor.
- The Daemon needs memory access: it launches the Client as a subreaper ancestor (ptrace_scope=1).
- `--observe` can attach to any running Client read-only.
