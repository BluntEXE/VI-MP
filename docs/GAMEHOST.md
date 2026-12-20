# GameHost: the client-to-game boundary

GameHost is a C++17 **source contract** for VI:MP's own client code. It gives a
built-in client subsystem an interface that can also be implemented by an
offline fake. It is not a public DLL ABI, an API for loading third-party
plugins, a new wire protocol, or a replacement for the resource scripting API.

The default path remains the existing launcher, the existing game runtime,
ViceHook and the VI:MP client. The new boundary is **inside** that client.
It does not make the game run without ViceHook, change a player's installation,
or make a Windows renderer work on macOS.

## Using the boundary

- For host metadata and lifecycle, include
  [the portable contract](../client/gamehost/contract.h) and [host metadata](../client/gamehost/host.h).
  At startup the client logs the compiled version, backend and capability mask. A compatible major
  version and a sufficient minor version are necessary but do not imply that
  a particular operation is available: check its capability separately.
  Capability flags describe host services, not runtime evidence that the
  game is initialized, a resource is loaded, or a rendered frame is visible.
- Built-in script registration is owned by the registering module. Registration
  requires both register and unregister operations, the module, and a non-null
  entry point. A false result means no call was dispatched. A true result
  means the host operation was dispatched, **not** that a game script ran.
  Teardown uses the same module owner. Do not add independent calls to both the
  adapter and the host for the same registration.
- Keep SDK-specific signatures in the backend. Preserve callback order, thread
  affinity and lifetimes when moving a caller. Do not invoke game operations
  from arbitrary network or browser callbacks.
- Resource authors should continue using the existing
  [client API](CLIENT-API.md) and [NUI](NUI.md) documentation. Network or
  resource version negotiation is independent of the GameHost API version.

The currently migrated production callers are the three built-in script registrations,
module teardown and game-thread yields (`lifecycle.h`), the three UI key handlers
and keyboard/pad frame blocks (`input.h` / `active_input.h`), the built-in HUD
and standalone preview (`renderer.h`), and named `GetEntityModel` reads
(`natives.h`). The renderer is link-time selected; the active input provider is
compile-time selected. Both use the shipped ViceHook implementation in-game.
Other native and game SDK consumers have not been migrated yet.

## Capability scope in v1

| Capability | What it means (and what it does not) |
|---|---|
| `script_lifecycle` | Built-in script registration and module-owned teardown; not resource hot reload. |
| `keyboard_events` | Delivery of keyboard transitions; not focus ownership or synthetic input. |
| `input_blocking` | Suppress the documented input groups for a frame; not capture of unrelated apps. |
| `overlay_drawing` | Immediate 2D primitives; not Chromium, WebView2, NUI composition or an FPS guarantee. |
| `entity_model` | A typed entity-model read; not a generic native invoker. |

## How to add a backend or domain

1. Name a concrete client call site that needs the abstraction. Start with the
   smallest operation that expresses its existing behavior.
2. Implement it first on the shipped backend. Preserve who owns data and when a
   callback's data is valid. Do not invent a game native or infer a capability
   from the OS name.
3. Run a fake host against both the success and unavailable paths. Migrate the
   caller once it gives the same result on the supported path. Avoid runtime
   fallback that repeats an operation with side effects.
4. For an alternate backend, use its supported API; leave unimplemented
   capabilities off. Passing the portable checks does not qualify a new backend
   for a release.

The separation between session logic and game access in
[Galahad's VIMP](https://github.com/Galahad555/vimp/blob/8d0762f11e05f391fc92f9bfb9fb00a88e33dbcb/README.md),
the separately named client adapter in
[AmericasM](https://github.com/Vonsek/AmericasM/blob/1f6f8edbe01fa6ea64bb4925608823db0a069b0b/crates/americasm-client-asi/Cargo.toml#L8-L19),
and the modular client dependencies in
[FasterMP](https://github.com/traidy2222/FasterMP/blob/c64de9ba4187346b87a7b144285ca4f49ce88918/mods/sixm/Cargo.toml#L8-L34)
are design references, **not** runtime or source dependencies.

## Verification and release boundary

Run the portable metadata, fake script-owner, input and typed model-read checks from the repository root:

```sh
c++ -std=c++17 -Wall -Wextra -Werror client/gamehost_contract_test.cpp client/gamehost/host_vicehook.cpp -o /tmp/gamehost_contract_test
/tmp/gamehost_contract_test
```

Also compile the normal Windows client with the pinned host SDK. Before
claiming live parity, compare the existing launcher flow against the changed
client in a private test session:

| Check | Required observation |
|---|---|
| Start and stop | Same profile and server; client reaches gameplay; callbacks are not duplicated on restart. |
| Input | A single key transition reaches the focused handler once. Closing a focused menu does not also trigger the game action. Inputs work again after release. |
| Rendering | Actual overlay pixels and interaction in the game window, including after resize. Logging a frame or creating a surface is insufficient. |
| Native calls | A known entity with a nonzero upper half in its model key yields the same full 64-bit result as the baseline. |
| macOS compatibility path | Check the real game window, menu interaction and focus restoration separately; Windows CI or a standalone browser is not evidence of Mac parity. |

These are acceptance checks, not completed gameplay results. Game recordings,
per-run logs and the private sync-bot harness do not belong in this API.
