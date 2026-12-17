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
| VisePulse | A VISE 1.4 guest script yields once and emits a deferred message. See `docs/VISE.md`. |

To create your own project, keep Hello.cpp and its CMake target, rename both and use an ID unique to your project. Use lowercase claim names for shared inputs. Claims are advisory and automatically released on module unregister.
