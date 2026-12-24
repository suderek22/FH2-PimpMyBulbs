# FH2 Pimp My Bulbs

See the [specification](SPECIFICATION.md) for the Paint Car feature and acceptance tests.

The development DLL registers with FH2 Mod Platform and checks the game build when the platform reports that game code is ready. The colour-edit state and local record storage are covered by a standalone test. The native Paint Car, save and lighting callbacks are pending.

The community symbols identify `LiveryPaintSelect::Update`, `LiveryColorSelect::Update` and `GarageLiveryAsyncSaveTask::vf7` as starting points for tracing the editor, picker and save lifecycle. Their names alone do not establish where to append tiles or where the game signals a successful save. Those call paths, the garage instance identifiers, and the per-vehicle emitters and projection must be verified before wiring the callbacks.

## Build

Use CMake, Ninja, an x64 Windows LLVM-MinGW toolchain, and the FH2 Mod Platform SDK. Set `FH2_PLATFORM_INCLUDE_DIR` to the SDK directory containing `fh2mod.h`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ "-DFH2_PLATFORM_INCLUDE_DIR=$env:FH2_PLATFORM_INCLUDE_DIR"
cmake --build build
ctest --test-dir build --output-on-failure
```

For a loader test, copy `build/FH2PimpMyBulbs.dll` into Azimuth's `fh2-mods` directory and look for the game-image check in the platform log after starting FH2.
