# FH2 Pimp My Bulbs

See the [specification](SPECIFICATION.md) for the Paint Car feature and acceptance tests.

The development DLL registers with FH2 Mod Platform and checks the game build when the platform reports that game code is ready. On the verified image it logs the first native Paint Car initialization, colour picker initialization and UI vehicle headlight activation observed in a session. The colour-edit state and local record storage are covered by a standalone test. The player-facing tiles and lighting changes are pending.

The community symbols identify `LiveryPaintSelect::Update`, `LiveryColorSelect::Update` and `GarageLiveryAsyncSaveTask::vf7` as starting points for tracing the editor, picker and save lifecycle. Their names alone do not establish where to append tiles or where the game signals a successful save. Those call paths, the garage instance identifiers, and the per-vehicle emitters and projection must be verified before wiring the callbacks.

The UI headlight state calls a stock on/off routine for the preview vehicle. The inspected Alfa Romeo 4C bundle has a light-instance table and a separate preset table. The preset table contains colour, intensity and cone parameters. Use those references to trace the runtime light instances and determine where the selected vehicle receives its own colour. Editing the shared preset would also affect other instances using it.

## Build

Use CMake, Ninja, an x64 Windows LLVM-MinGW toolchain, and the FH2 Mod Platform SDK. Set `FH2_PLATFORM_INCLUDE_DIR` to the SDK directory containing `fh2mod.h`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ "-DFH2_PLATFORM_INCLUDE_DIR=$env:FH2_PLATFORM_INCLUDE_DIR"
cmake --build build
ctest --test-dir build --output-on-failure
```

Each build embeds `suderek` as Author and CompanyName. FileVersion, ProductVersion and the loader registration version come from the CMake project version.

For a loader test, copy `build/FH2PimpMyBulbs.dll` into Azimuth's `fh2-mods` directory. Open Paint Car and select a stock paint tile. Check the platform log for the first two scene messages. The headlight trace fires when the game requests headlight activation for a UI vehicle. Set `PIMP_MY_BULBS_TRACE=OFF` at CMake configure time to build without the probes.

The loader log confirmed all three original traces in 0.2.0 on FH2 Mod Platform 2.10.0. In 0.3.0, entering Paint Car also traces the native collection's stock append operations and the first focused item's identity. Each stock append site logs once per launch, with the index, internal identifier and numeric part ID. These values establish the existing order and the list boundary where the new tiles can be appended.
