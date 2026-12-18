# Native examples

From the package root containing `sdk/`, use an x64 MSVC shell and run `cmake -S sdk/examples/native -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release`, then `cmake --build build/native`. For a Visual Studio solution, use `cmake -S sdk/examples/native -B build/vs -A x64`, then `cmake --build build/vs --config Release`. Keep build output outside the examples tree.

Start with Hello. Copy only the ASIs you want and any matching .shvi.json files into the runtime's plugins directory. For PackReader, copy the demo folder into the sibling packs directory. Restart the host after changing any of these files.

| Example | Expected result |
| --- | --- |
| Hello | The first gameplay tick prints a greeting to shvi.log. |
| InputHud | F3 queues one short notification on the next tick. Requires keyboard and presentation capabilities. |
| EntityCount | A script logs the vehicle pool count once, without editing the world. |
| PackReader | Loading the plugin reads demo/title and prints the data pack message. |
| MountReader | Reads the first 64 bytes or less of a verified stage. See `docs/MOUNT.md` for the sample data. |
| SessionProbe | Checks 120 active ticks, a script yield and the game clock. See [Check an offline session](#check-an-offline-session). |
| VisePulse | A VISE 1.4 guest script yields once and emits a deferred message. See `docs/VISE.md`. |

To create your own project, keep Hello.cpp and its CMake target, rename both and use an ID unique to your project. Use lowercase claim names for shared inputs. Claims are advisory and automatically released on module unregister.

## Check an offline session

Build the examples and place `SessionProbe.asi` and `SessionProbe.shvi.json` together in the active plugins folder. Start offline story mode on build `1794606036`, keep gameplay unpaused for at least 120 active ticks and look for `SessionProbe` in `shvi.log`. The probe reads the game clock without modifying the world, saves, controls or display. It requires an integrated host with ABI 1.18 or later in the 1.x series.

- `PENDING` confirms registration. If the session never reaches gameplay, it can remain pending. A missing result gives no evidence of successful gameplay.
- `PASS` confirms 120 consecutive active tick numbers, a script that yielded and resumed on the next tick, matching build and profile data, and two nonzero readings of `GET_GAME_TIMER` showing forward progress. The result records the host, profile, build, runtime, ABI and timer samples.
- `INCOMPLETE` means the probe unloaded early or could not confirm clock progress. Check that the game was running unpaused and the timer native was available.
- `FAIL` identifies a failed check in `reason`. Check the host and manifest diagnostics if registration failed or the loader skipped the plugin.

Each run checks one session. Rendering, input, other plugins and long-term stability require separate tests. Move both files out of the plugins directory with the game closed when you finish testing.
