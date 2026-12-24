# FH2 Pimp My Bulbs

## Player experience

Add **Paint Headlights** and **Paint Taillights** to **Design Editor → Paint Car**, immediately after the existing paint options, in that order. Use distinct front and rear lamp icons in the tile layout shown in the mockup. Both tiles follow the existing focus, scrolling, selection, back and save controls. Selecting a tile frames the relevant end of the car and previews the lights on while the colour picker is open. Leaving the preview restores the camera and lighting state through the normal editor flow.

Each tile opens the standard solid-colour picker with a **Factory Colour** choice. A single selection sets both the lit lamp surface and the light cast by that lamp group. Front and rear selections are independent. Changing a swatch previews both effects together. Confirming the picker keeps the selection in the current editor session. Back cancels the current picker preview. Saving the design commits both selections through the normal save action. Discarding the editor session restores the last saved selections. Factory Colour restores the vehicle's original lighting for that group.

### Lamp glass tint

Add **Tint Headlight Glass** and **Tint Taillight Glass** after the two lamp-colour tiles. Use the same colour and tint controls as window tint, with distinct front and rear lens icons. The rear option includes the centre brake-light lens on vehicles equipped with one. Preview and reset the lens materials independently of the bulb and beam colours. Store both glass selections with the owned car and preserve the glass materials on other vehicles.

Resolve lens meshes from the installed car's active scene parts. The local car archives use `glassLHL` and `glassRHL` for front lenses, `glassLTL` and `glassRTL` for rear lenses, and both `glassCTL` and `glassCHMSL` for centre brake lenses. Some cars use custom rear meshes. Match the scene part and its material slot together, since the material preset names can be shared across lenses. Verify that changing one owned car's lens leaves another instance of the same model, the window glass and the brake intensity unchanged.

The inspected Alfa's clear, tinted and red lens presets share the `gls_ch2glossopacityemissive` shader. Its windshield uses `car_windsheild`. The glass shader's PC reflection includes `GlassColorColorParam`, `OpacityColorMultiply_floatVal` and `OpacityA_floatVal`. Verify the Azimuth runtime bindings before writing either parameter. The two glass selections use the same local owned-car record as bulb colours, with optional RGB and opacity for each lens group. Existing lamp-only records remain readable.

## Lighting and persistence

- Apply the headlight colour to the active headlamp emitters and their projected beams, including any low and high beam variants the car uses. Apply the taillight colour to the tail and brake emitters and the rear light spill the game already renders. Preserve brake intensity changes. On vehicles with a shared rear emitter, keep signalling and reverse functions distinct and restore the appropriate tint when the emitter returns to tail or brake duty.
- Preserve activation rules, brightness controls, beam shape, range, lens appearance when unlit, and damage behaviour. Keep the lamp surface and its existing projection visually consistent through weather, lighting and camera changes. Vehicles without a stock projection for a group retain their stock lighting geometry.
- Scope the tint to the player's current garage car. Apply it when that car is loaded, after respawns and when returning from gameplay. Resolve the vehicle and light objects again when the game replaces them. Keep other vehicles on their factory settings.
- Store optional front and rear solid colours in versioned, mod-owned local data keyed by a verified stable profile and garage vehicle identity. Different copies of the same model can have different colours. A missing selection means Factory Colour. Write the pair atomically when the normal paint save succeeds. If the mod write fails, preserve the last valid record and surface a localized failure message. Missing, invalid or unsupported records fall back to factory lighting. Shared designs carry their normal game data. Lamp colours are local to the garage vehicle.
- Keep the feature local and offline for the first release. Dispose of temporary preview state on cancellation, car change, editor exit and feature disable.

## Platform and integration

Target the x64 Azimuth build of Forza Horizon 2 and **FH2 Mod Platform 2.9.10 or later**. Build a native platform DLL that exports `fh2mod_init` and uses the platform's supplied game image and services. Distribute it for the Azimuth `fh2-mods` directory. Keep the platform loader as a separate dependency. Review the [FH2 Mod Platform repository](https://github.com/Trinculo54/fh2-mod-platform) and its [developer documentation](https://fh2mods.com/developers/docs).

Prefer local UI and string resources where the platform supports them. Prototype insertion into the existing Paint Car tile list, the preview and save callbacks, stable garage identity, and vehicle-scoped emissive and projected-light updates. Treat each integration point as unverified until demonstrated in the target game. Prefer documented platform services. Where a hook is needed, validate the build and expected bytes, wait for Extra Options through the platform's code-readiness service, chain the supplied original, and perform UI and renderer work on their owning threads. Guard game-memory reads and disable the affected feature with one diagnostic if validation fails. A failed initialization should leave the stock editor usable and return success to the host per its mod contract.

Use the 2.9.10 SDK/API surface as the compatibility floor once the exact build is identified. The upstream public release list showed 2.9.4 followed by 2.10.0 when this specification was written. Obtain the exact 2.9.10 build and SDK or corresponding source revision for the minimum-version test. Also test a later public release. Runtime compatibility with 2.9.10 remains an acceptance check. See the [upstream releases](https://github.com/Trinculo54/fh2-mod-platform/releases).

Use locally configured game, SDK and test-install directories. Keep machine-specific paths, skill files, credentials, game assets and test binaries out of version control.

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
| Save and recovery | Cancel a preview, discard a confirmed edit, save and reload, restart the game, change profiles and switch between two copies of the same model. Reset each group independently. Test a failed write and invalid local data. |
| Compatibility | Run on the exact minimum and a later release. Test alongside Extra Options, with the feature disabled, and with an unavailable integration point. Verify the stock editor remains usable and vanilla designs remain readable when the mod is removed. |
| Localization | Capture both tiles and the picker in every shipped player locale. Review glyphs, clipping, focus and prompts. Include the Traditional Chinese, Japanese and Korean fallback-font checks. |
