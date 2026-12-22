# RC5 · Optional story calls

[Simplified Chinese](RC5.zh-CN.md)

The Windows x64 runtime still uses the 392-byte SHVI ABI 1.18 table. An ASI does not need a manifest, another plugin, a second loader or a companion executable. The base, portable and resource APIs keep their previous entry points.

On build 1794606036 the integrated profile checks the installed game independently for account operations, mission requests, permitted cutscene skips and license plate text. It can expose different subsets. The catalog feeds runtime discovery and by-name lookup. Portable and callback hosts lacking the feature report it unavailable. An SDK header is not evidence that an operation is available at runtime.

Use [story.h](../sdk/include/shvi/story.h) for the names, slot counts, valid ranges and return types. Probe every required name with native_exists. Dispatch on the game callback thread, with the session active and the relevant game object still valid. A negative error or a refused operation must not be retried automatically. A mission request is asynchronous. A successful request means that the command was accepted. An account change should be checked on subsequent ticks. A plate is packed by value. No caller-owned buffers are held by the new operations.

VI_SCRIPT_PIN_READY checks the script context and available pin slots. Submit and pin within the same callback. Never poll an unpinned task after a yield. Allow a pinned request to finish even if its UI closed in the meantime.

The tests use synthetic data. This build has no in-game verification. The DLL embeds its runtime source and the attribution under third_party/story. An application linking only the header contract is free to use any subset.
