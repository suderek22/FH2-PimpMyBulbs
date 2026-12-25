# PimpMyBulbs technical specification

## Player experience

Add **Paint Headlights** and **Paint Taillights** to **Design Editor → Paint Car**, immediately after the existing paint options, in that order. Use distinct front and rear lamp icons in the tile layout shown in the mockup. Both tiles use the native menu navigation, with a bonnet camera for headlights and a wing camera for taillights. Selecting a tile frames the relevant end of the car and previews the lights on while the colour picker is open. Leaving the preview restores the camera and lighting state through the normal editor flow.

Each tile opens the standard solid-colour picker with a **Factory Colour** choice. A single selection sets both the lit lamp surface and the light cast by that lamp group. Front and rear selections are independent. Changing a swatch previews both effects together. Confirming the lamp picker writes the current pair immediately. Back cancels the current picker preview and restores the last confirmed colours. Native design saves continue to handle normal paint. Factory Colour restores the vehicle's original lighting for that group.

### Lamp glass tint

Use the existing headlight and taillight tiles for glass, bulb glow and beam colour. The chosen swatch controls all three for its lamp group. The rear option includes the centre brake-light lens on vehicles equipped with one. A custom swatch uses fixed glass opacity, while Factory Colour restores the stock lens values. Preview, confirm and cancel all three effects together and preserve the glass materials on other vehicles.

Resolve lens meshes from the installed car's active scene parts. The local car archives use `glassLHL` and `glassRHL` for front lenses, `glassLTL` and `glassRTL` for rear lenses, and both `glassCTL` and `glassCHMSL` for centre brake lenses. Some cars use custom rear meshes. Match the scene part and its material slot together, since the material preset names can be shared across lenses. Verify that changing one owned car's lens leaves another instance of the same model, the window glass and the brake intensity unchanged.

The inspected Alfa's clear, tinted and red lens presets share the `gls_ch2glossopacityemissive` shader. Its windshield uses `car_windsheild`. The renderer uses `GlassColorColorParam` and `OpacityA_floatVal` in private lens materials. Existing lamp-colour records supply the same swatch to the glass after a restart.

## Lighting and persistence

- Apply the headlight colour to the active headlamp emitters and their projected beams, including any low and high beam variants the car uses. Apply the taillight colour to the tail and brake emitters and the rear light spill the game already renders. Preserve brake intensity changes. On vehicles with a shared rear emitter, keep signalling and reverse functions distinct and restore the appropriate tint when the emitter returns to tail or brake duty.
- Preserve activation rules, brightness controls, beam shape, range and damage behaviour. A selected lens tint remains visible when the bulb is off. Keep the lamp surface and its existing projection visually consistent through weather, lighting and camera changes. Vehicles without a stock projection for a group retain their stock lighting geometry.
- Scope the tint to the player's current garage car. Apply it when that car is loaded, after respawns and when returning from gameplay. Resolve the vehicle and light objects again when the game replaces them. Keep other vehicles on their factory settings.
- Store optional front and rear solid colours in versioned, mod-owned local data keyed by a verified stable profile and garage vehicle identity. Different copies of the same model can have different colours. A missing selection means Factory Colour. Write the pair atomically on picker confirmation. If the mod write fails, preserve the last valid record, log the failure and keep the new choice for the current session. Missing, invalid or unsupported records fall back to factory lighting. Shared designs carry their normal game data. Lamp colours are local to the garage vehicle.
- Keep the colours local to the player. The registration leaves the platform offline-only restriction disabled. Multiplayer replication has not been verified. Dispose of temporary preview state on cancellation, car change, editor exit and feature disable.

## Platform and integration

Target the x64 Azimuth build of Forza Horizon 2 and **FH2 Mod Platform 2.9.10 or later**. Build a native platform DLL that exports `fh2mod_init` and uses the platform's supplied game image and services. Distribute it for the Azimuth `fh2-mods` directory. Keep the platform loader as a separate dependency. Review the [FH2 Mod Platform repository](https://github.com/Trinculo54/fh2-mod-platform) and its [developer documentation](https://fh2mods.com/developers/docs).

Prefer local UI and string resources where the platform supports them. Prototype insertion into the existing Paint Car tile list, the preview and save callbacks, stable garage identity, and vehicle-scoped emissive and projected-light updates. Treat each integration point as unverified until demonstrated in the target game. Prefer documented platform services. Where a hook is needed, validate the build and expected bytes, wait for Extra Options through the platform's code-readiness service, chain the supplied original, and perform UI and renderer work on their owning threads. Guard game-memory reads and disable the affected feature with one diagnostic if validation fails. A failed initialization should leave the stock editor usable and return success to the host per its mod contract.

Use the 2.9.10 SDK/API surface as the compatibility floor once the exact build is identified. The upstream public release list showed 2.9.4 followed by 2.10.0 when this specification was written. Obtain the exact 2.9.10 build and SDK or corresponding source revision for the minimum-version test. Also test a later public release. Runtime compatibility with 2.9.10 remains an acceptance check. See the [upstream releases](https://github.com/Trinculo54/fh2-mod-platform/releases).

Use locally configured game, SDK and test-install directories. Keep machine-specific paths, skill files, credentials, game assets and test binaries out of version control.

## Implementation and build

- `src/selector.cpp` appends both lamp tiles after window tint and uses the native wheel-style colour picker. Swatch and Fine Tune hooks route lamp preview, acceptance and cancellation to the lamp state. The native colour presence byte distinguishes None from an actual black swatch.
- `src/beam_preview.cpp` uploads tint only to bulb and beam presets owned by the relevant lamp records. Temporary CPU edits are restored after upload. The editor forces its preview lights while the picker is open. Free roam uses normal light activation. Pause and Photo Mode retain the last driven owned car while their scene updates are active.
- Lens changes use private material overrides and refresh the affected draw groups. Custom lens opacity is fixed. Factory Colour restores the stock RGB and opacity values. The renderer rechecks overrides when the game reloads lens materials. Unmapped lamps and presets shared with unrelated consumers can keep stock colours.
- `src/lighting.cpp` stores `.pmb` files below `fh2-mods/PimpMyBulbs/garage-colours`. The record key combines the single local player container ID with the owned garage ID and model ordinal. When that player slot cannot be identified, choices last for the current session. A lamp-only version 1 record is 13 bytes. It contains `PMBL`, a version byte, then a presence byte and RGB triple per lamp group. Version 2 records from development remain readable. The 1.0 picker uses one RGB value per group for all effects.
- The two Paint Car icon textures are embedded as SwatchBin resources. The source artwork is in `assets`. [SwatchBin tooling reference](https://github.com/qiangqiang101/FH2-Underglow/blob/main/tools/icontools/swatch.py)
- Registration sets `github_repo` to `suderek22/FH2-PimpMyBulbs` and enables `check_updates`. The platform checks public GitHub Releases. Release ZIP files contain the DLL, a player `readme.txt`, and `license.txt`.

Use CMake, Ninja, a Windows x64 LLVM-MinGW toolchain, and the FH2 Mod Platform SDK. Loader registration, FileVersion and ProductVersion derive from the CMake version. Author and CompanyName are `suderek`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ "-DFH2_PLATFORM_INCLUDE_DIR=$env:FH2_PLATFORM_INCLUDE_DIR" -DCMAKE_BUILD_TYPE=Release -DPIMP_MY_BULBS_TRACE=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

Set `PIMP_MY_BULBS_TRACE=ON` to log stock Paint Car collection and focus probes, including the front, rear and centre lens models on the active editor car. The minimum-version target is 2.9.10. Local runtime tests used platform 2.10.0.

## Localization

Ship translations for both tiles, Factory Colour, and any mod-owned status, error or availability text. Reuse the game's localized picker controls wherever possible. Select strings with the game's active text language. Maintain separate regional strings for British English and Mexican Spanish where the terminology differs. Use English fallback for an unresolved locale and treat a missing string in any supported locale as a release defect.

The shipped `Main.str` archives and local override directories agree on the following player locale IDs. `DEV` and `LOC` are internal tables.

| Game locale | Language | Headlights | Taillights | Factory Colour |
| --- | --- | --- | --- | --- |
| EN | English | Paint Headlights | Paint Taillights | Factory Color |
| GB | British English | Paint Headlights | Paint Taillights | Factory Colour |
| br | Brazilian Portuguese | Pintar faróis | Pintar lanternas traseiras | Cor de fábrica |
| CHT | Traditional Chinese | 車頭燈 | 車尾燈 | 原廠色 |
| cz | Czech | Nalakovat světlomety | Nalakovat zadní světla | Tovární barva |
| DE | German | Scheinwerfer lackieren | Rückleuchten lackieren | Werksfarbe |
| ES | Spanish (Spain) | Pintar faros | Pintar pilotos traseros | Color de fábrica |
| FR | French | Peindre les phares | Peindre les feux arrière | Couleur d’origine |
| HU | Hungarian | Fényszórók festése | Hátsó lámpák festése | Gyári szín |
| IT | Italian | Vernicia fari | Vernicia luci posteriori | Colore di fabbrica |
| JP | Japanese | ヘッドライト | テールライト | 純正色 |
| KO | Korean | 전조등 도색 | 후미등 도색 | 순정 색상 |
| MX | Mexican Spanish | Pintar faros | Pintar luces traseras | Color de fábrica |
| nl | Dutch | Koplampen spuiten | Achterlichten spuiten | Fabriekskleur |
| PL | Polish | Maluj reflektory | Maluj tylne światła | Kolor fabryczny |
| RU | Russian | Покрасить фары | Покрасить задние фонари | Заводской цвет |

These are draft display strings. Review terminology, casing and fit against the native Design Editor in each locale. Follow the platform's [translation guidance](https://fh2mods.com/developers/docs/translating) and [string table reference](https://fh2mods.com/developers/docs/string-tables) when wiring the resources into the menu.

The game’s `Fonts.zip` configures `DFYuanMedium-B5` for Traditional Chinese (`CHT`) and `DFGHSGothic-W5` for Japanese (`JP`) as the Anthem UI fallback fonts. The game ships a Traditional Chinese table and the package lists Hong Kong and Taiwan Chinese. No dedicated Simplified Chinese string table was found. The Japanese table and fallback support a Japanese UI. The presence of a fallback font alone establishes no individual label's coverage.

The installed `.vfont` glyph tables cover every character in the 16 draft label sets with each of Anthem A through D and the configured locale fallback. That includes the Japanese `ヘ` and `純` and Traditional Chinese `燈`, `頭`, `尾` and `原`, which were absent from the respective stock `Main.str` scans. The font lookup technique comes from [FH2-Underglow's glyph script](https://github.com/qiangqiang101/FH2-Underglow/blob/main/tools/vfont.py). Before release, render the final strings in the actual Paint Car controls and review missing glyphs, clipping and punctuation.

## Acceptance tests

| Area | Pass condition |
| --- | --- |
| Paint Car navigation | Both tiles appear after the existing options and work with controller and keyboard. Camera, focus and stock paint actions behave correctly before and after each edit. |
| Coupled preview | Visibly different front and rear swatches update the matching emissive surfaces and any stock projections immediately. Compare screenshots with fixed exposure where available. Confirm that colour appears on the lit road or a nearby surface as well as on the lamp. |
| Lighting states | Test in the paint shop and outside at night in dry and wet conditions. Cover low and high beams where supported, braking, reverse, turn signals where present, and damaged or missing emitters. Confirm that the tint follows the correct light function. |
| Vehicle coverage | Test a stock car with conventional lamps, a car with LED or shared rear lamps, and a car with no rear projection. Test camera and distance transitions that switch vehicle level of detail. |
| Save and recovery | Cancel a preview, confirm a swatch, restart the game, change profiles and switch between two copies of the same model. Reset each group independently. Test a failed write and invalid local data. |
| Compatibility | Run on the exact minimum and a later release. Test alongside Extra Options, with the feature disabled, and with an unavailable integration point. Verify the stock editor remains usable and vanilla designs remain readable when the mod is removed. |
| Localization | Capture both tiles and the picker in every shipped player locale. Review glyphs, clipping, focus and prompts. Include the Traditional Chinese, Japanese and Korean fallback-font checks. |
