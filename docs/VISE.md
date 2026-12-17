# VISE guest support

A trusted Windows x64 ASI with a `vise_plugin_init` export can opt in with a matching [manifest](MANIFESTS.md). Use `"api": "vise"` explicitly. For example, build [VisePulse](../sdk/examples/native/VisePulse.cpp) and place its ASI and [sidecar](../sdk/examples/native/VisePulse.shvi.json) together in the selected plugins directory. The sample yields once, queues a message and logs its receipt on the next active tick.

Use exactly one owner for the plugin. If the runtime detects an existing VISE core, it declines VISE guests. Loading ScriptViceHookVI inside an external VISE host uses the separate 1.1 adapter described in [services](SERVICES.md).

## ABI and capabilities

Guest tables keep the bundled VISE 1.1 prefix. The [extension header](../sdk/include/shvi/vise_guest.h) provides size-checked views through minor 4. Use it with the bundled `third_party/vise/include/vise.h`. Code built with another VISE SDK should use that SDK's own table definitions. Always check the major, minor, size and relevant capabilities. The native ScriptHookVI C ABI remains 1.18.

| Feature | Availability |
| --- | --- |
| Logging and tick callbacks | `script_tick`. Up to 32 tick registrations per guest. |
| Resolve and invoke a native | `natives` plus an available, allowed catalog entry. Only from a guest tick, event callback or script in an active session. Portable tests have no game backend. |
| Presentation and menu status | `overlay` provides a post-draw callback. Tab captions are advisory. `is_menu_open` observes SHVI input capture. There is no shared VISE menu. |
| Image metadata | `target_image` requires a recognized, matching title profile and an unblocked Larp session. |
| Events, ABI 1.3 | `events` provides named and wildcard subscriptions, synchronous dispatch in a guest script context and deferred delivery. |
| Cooperative scripts, ABI 1.4 | `fibers` provides script registration, cancellation and timed waits. |
| HUD and keyboard, ABI 1.4 | `overlay_draw` and `keyboard` require the corresponding Larp facilities. Both are unavailable on a portable host. |

This is a subset of VISE. Typed interface invocation, a shared ImGui tab, later guest ABI versions and game VFS integration are unavailable. Passing a version check cannot guarantee a specific mod will work. See [third-party tests](THIRD_PARTY_TESTS.md) and [DUET](DUET.md).

## Lifetime and threading

Register ticks, scripts, key handlers, HUD and presentation callbacks during `vise_plugin_init`. Each class has 32 slots for the registration lifetime. The callback address must belong to the registering module. Keep state valid through the last callback, including a self-removing callback. A busy registration can return `VISE_ERR_UNAVAILABLE` on attempted removal from another thread. Check the result before releasing state. Stop and join plugin-owned workers before returning from shutdown.

- Scripts run on the script thread. `script_wait(ctx, ms)` accepts a finite value from 0 through 60,000 ms. Fractional values round up. Zero yields until the next active tick. Return from the entry point to finish. Cancelling a suspended fiber drops its stack without C++ unwinding. Arrange explicit cleanup outside that stack. Do not yield with locks held.
- Key callbacks get a virtual key, a down/up value and Shift, Control, Alt and repeat bits. The host tracks game-window key messages and forgets held keys on focus loss. The HUD callback receives a borrowed [draw table](../sdk/include/shvi/vise_draw.h) for this frame only. It supports filled and outlined rectangles, lines, text and measurement in pixels. Colors use floating-point RGBA from zero to one.
- Window and render callbacks should only capture state or post deferred events. Never invoke game functions or wait from them. The runtime suspends guest delivery while the offline or readiness gate is closed. A fault disables the affected callback. Native modules still execute in the host process.

## Events

Names are case-sensitive UTF-8 strings of 1 to 128 bytes without NUL. Subscribe to `*` for all messages. Emitting a wildcard is invalid. An optional payload is one JSON value of at most 32,768 UTF-8 bytes without embedded NUL. A zero-length view means no payload. The runtime copies queued inputs. Callback views expire when the callback returns.

Subscriptions may also be changed at runtime. Each guest can have 32 active handlers, with 512 across the session. Emitting from a guest tick, script or event handler is synchronous by default. Use `SHVI_VISE_DEFERRED` for the next active tick and `SHVI_VISE_EXCLUDE_SELF` to skip the sender. Emissions from initialization, window, render or worker code are queued. A deferred event emitted while draining a batch waits for the next batch. Queued messages are dropped if the sender unloads. New publications and subscriptions stop at shutdown.

The pending queue accepts at most 256 messages and 1 MiB of names plus payloads. Synchronous dispatch has a separate 512-message budget per active tick and a nesting limit of eight. Check for `VISE_ERR_UNAVAILABLE` and back off on overload. An event handler may use supported natives but cannot suspend the running fiber.
