# FH2 Pimp My Bulbs

See the [specification](SPECIFICATION.md) for the Paint Car feature and acceptance tests.

The 0.4.0 development build appends **Paint Headlights** and **Paint Taillights** after the six stock Paint Car tiles on the verified game build. Each tile opens a Windows RGB picker. The mod retains accepted selections independently for the current process and logs the RGB values. The tiles reuse the stock tint icon while the dedicated icons are pending. The native picker, per-car saving, lamp and beam updates, and localized tile labels remain pending.

The community symbols identify `LiveryPaintSelect::Update`, `LiveryColorSelect::Update` and `GarageLiveryAsyncSaveTask::vf7` as starting points for tracing the editor, picker and save lifecycle. Their names alone do not establish where to append tiles or where the game signals a successful save. Those call paths, the garage instance identifiers, and the per-vehicle emitters and projection must be verified before wiring the callbacks.

The UI headlight state calls a stock on/off routine for the preview vehicle. The inspected Alfa Romeo 4C bundle has a light-instance table and a separate preset table. The preset table contains colour, intensity and cone parameters. Use those references to trace the runtime light instances and determine where the selected vehicle receives its own colour. Editing the shared preset would also affect other instances using it.

[FH2-Underglow](https://github.com/qiangqiang101/FH2-Underglow) observes the game's current garage ID getter. It uses the ID of an owned car and checks the model ordinal to handle reused IDs. Its renderer code documents the separate beam and glow records and shows how to allocate and attach a private beam preset. Pimp My Bulbs uses separate work for the Paint Car integration and will keep its choices in mod-owned storage.

## Build

Use CMake, Ninja, an x64 Windows LLVM-MinGW toolchain, and the FH2 Mod Platform SDK. Set `FH2_PLATFORM_INCLUDE_DIR` to the SDK directory containing `fh2mod.h`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ "-DFH2_PLATFORM_INCLUDE_DIR=$env:FH2_PLATFORM_INCLUDE_DIR"
cmake --build build
ctest --test-dir build --output-on-failure
```

Each build embeds `suderek` as Author and CompanyName. FileVersion, ProductVersion and the loader registration version come from the CMake project version.

For a selector test, copy `build/FH2PimpMyBulbs.dll` into Azimuth's `fh2-mods` directory and open Paint Car. Select each new tile and use the mouse or keyboard to confirm a different colour. Reopen each picker to see its current selection, and cancel a change to verify it leaves that selection intact. Check the platform log for both accepted RGB values. Set `PIMP_MY_BULBS_TRACE=OFF` at CMake configure time to build without the diagnostic probes.

The loader log confirmed all three original traces in 0.2.0 on FH2 Mod Platform 2.10.0. The 0.3.0 run confirmed the stock collection order and native focus callback. Each stock append site logs once per launch, with the index, internal identifier and numeric part ID.
