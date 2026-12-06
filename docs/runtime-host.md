# Runtime host

Register a `RuntimeClient` outside `DllMain` with `RegisterRuntimeClient(client)`. The SDK binds the loaded runtime and returns a move-only `RuntimeSubscription`. Clients share one process-resident host and world hook.

## Callbacks

| Callback | Thread | Responsibility |
|---|---|---|
| `Prepare` | Engine-attached metadata worker | Resolve declarations and construct native services |
| `BeforeFrame` | Official world thread | Open an optional frame scope |
| `Frame` | Official world thread | Advance work or drain ownership when stopping |
| `AfterFrame` | Official world thread | Finish the frame scope |

Use `Prepare(RuntimeMetadata&)` to bind required interfaces and construct local services. The SDK installs the resulting hooks before publishing the client as running. Create scene objects only in official-frame callbacks.

Initialization is serialized against frame delivery; official updates skip SDK delivery while initialization holds the dispatcher. For each batch, the host invokes `BeforeFrame`, then `Frame` in registration order, then `AfterFrame` in reverse order, outside registration locks. Exceptions are isolated per client. Returning `true` from `Frame` declares ownership drained and releases the client after `AfterFrame` succeeds.

## Shutdown

Keep the subscription while the client is active. `RequestStop()` (or destruction) stops only that client; after successful preparation, cleanup still requires official frames. Observe `Status()` until `Stopped` or preparation `Failed`. Hooks and runtime infrastructure remain loaded for later clients; DLL hot-unloading is unsupported.

## Diagnostics and timing

- **Startup diagnostics**: `ObserveRuntimeDiagnostics(sink)` receives synchronous preparation events (`Begin`, `End`, `Failed`, elapsed microseconds, detail text) on the preparation thread. Subscribe before starting clients, copy events off the callback thread, and drop the returned subscription to stop delivery. Sink exceptions do not propagate.
- **Metadata queries**: Named queries use the engine's class lookup on demand and cache successful results; failed lookups report the target without triggering a full type census. Full enumeration requires explicit `TypeCount` / `TypeNames` / indexed queries.
- **Scoped operation timing**: `OperationTrace` and `OperationSpan` collect synchronous thread-local inclusive/self/max timings and native call counts through the DLL's invocation wrappers, delivering aggregate rows to the sink after the root scope ends.

## Status

`ReadRuntimeHostStatus()` reports shared startup, thread attachment and frame counters; subscription status reports per-client preparation, errors and completion. The preparation worker detaches before frame delivery. Infrastructure startup failure is terminal; individual client preparation failures affect only that client.
