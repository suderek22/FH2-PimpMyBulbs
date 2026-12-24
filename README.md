# FH2 Pimp My Bulbs

See the [specification](SPECIFICATION.md) for the Paint Car feature and acceptance tests.

The development build appends **PAINT HEADLIGHTS** and **PAINT TAILLIGHTS** after the six stock Paint Car tiles. Each tile has a dedicated lamp icon and opens the game's wheel-style Colour Select palette. The lamp actions intercept stock swatch preview and confirmation so those actions target lamp colours instead of wheel paint.

Swatch focus previews projected beam and bulb glow colour on the editor vehicle. The renderer temporarily tints only presets used exclusively by the selected vehicle's corresponding lamp records. Rear recolouring covers mapped stock tail and brake channels, including sequential brake and combined tail/brake channels. The game still controls brightness, and shared turn-signal and reverse channels keep their stock colours. Confirming associates the colour pair with the current owned garage vehicle when the native garage ID is available. The same pair can then be applied in free roam, Photo Mode and the pause menu, and restored when the same vehicle reopens in the editor. Back restores the last confirmed pair. The light switch returns to its prior setting when the picker closes. Free-roam activation and daylight thresholds follow the stock game. Bulb glow is the game's dynamic halo and lens flare effect. Some vehicles also have baked lamp colours in their materials.

Photo Mode keeps the last driven owned car eligible for tinting during its native scene updates, when physics and the normal car update are paused. Confirmed lamp colours are saved under the mod's own data directory and restored across sessions for the local player. Records use the identifier of the single user container in Azimuth's player slot, the owned garage ID and the car model. If the local player slot cannot be identified, colours are available for the current session.

Headlight and taillight glass tint icons are designed. With diagnostic probes enabled, opening Paint Car logs how many front, rear and centre brake-light lens models were found in the active car's scene. A developer launch with the `PIMP_MY_BULBS_GLASS_PROBE` environment variable set to `1` tries fixed cyan front and purple rear tints on the driven car's private lens materials. Probe changes are session-only. The glass controls and restoration of the factory materials are still in development.

Headlights use the stock bonnet camera. Taillights use the stock rear-wing camera. These are selected on tile focus and reapplied after the colour palette opens.

The tile labels use the active game text language through Platform API 10. The labels ship in all 16 player locales and use native wide strings in Paint Car.

The community symbols identify `LiveryPaintSelect::Update`, `LiveryColorSelect::Update` and `GarageLiveryAsyncSaveTask::vf7` as starting points for tracing the editor, picker and save lifecycle. Their names alone do not establish where to append tiles or where the game signals a successful save. Those call paths, the garage instance identifiers, and the per-vehicle emitters and projection must be verified before wiring the callbacks.

The UI headlight state calls a stock on/off routine for the preview vehicle. The inspected Alfa Romeo 4C bundle has a light-instance table and a separate preset table. The preset table contains colour, intensity and cone parameters. Use those references to trace the runtime light instances and determine where the selected vehicle receives its own colour. Editing the shared preset would also affect other instances using it.

[FH2-Underglow](https://github.com/qiangqiang101/FH2-Underglow) observes the game's current garage ID getter. It uses the ID of an owned car and checks the model ordinal to handle reused IDs. Its renderer code documents the separate beam and glow records and shows how to allocate and attach a private beam preset. Pimp My Bulbs uses separate work for the Paint Car integration and will keep its choices in mod-owned storage.

## Build

Use CMake, Ninja, an x64 Windows LLVM-MinGW toolchain, and the FH2 Mod Platform SDK with API 10 or later for translated labels. Set `FH2_PLATFORM_INCLUDE_DIR` to the SDK directory containing `fh2mod.h`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ "-DFH2_PLATFORM_INCLUDE_DIR=$env:FH2_PLATFORM_INCLUDE_DIR"
cmake --build build
ctest --test-dir build --output-on-failure
```

Each build embeds `suderek` as Author and CompanyName. FileVersion, ProductVersion and the loader registration version come from the CMake project version.

For a selector test, copy `build/FH2PimpMyBulbs.dll` into Azimuth's `fh2-mods` directory and open Paint Car. Confirm a colour for **PAINT HEADLIGHTS**, reopen its picker and move to another swatch, then press Back. Check that the first colour returns and stock wheel paint remains intact. Test **PAINT TAILLIGHTS** on a car with mapped stock rear lights and check the platform log for beam and bulb glow uploads. With the headlights on in free roam, pause for at least five seconds and check both the bulb glow and the light on the road before and after resuming. Repeat in Photo Mode. Set `PIMP_MY_BULBS_TRACE=OFF` at CMake configure time to build without the diagnostic probes.

The original PNG art and its game-format copies are in `assets`. The two SwatchBin resources are embedded in the DLL and registered through FH2 Mod Platform. The conversion uses [FH2-Underglow's SwatchBin tool](https://github.com/qiangqiang101/FH2-Underglow/blob/main/tools/icontools/swatch.py).

The loader log confirmed all three original traces in 0.2.0 on FH2 Mod Platform 2.10.0. The 0.3.0 run confirmed the stock collection order and native focus callback. Each stock append site logs once per launch, with the index, internal identifier and numeric part ID.
