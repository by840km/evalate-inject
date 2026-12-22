# Vanish GUI: donor port to native C++ / ImGui

Donor: the standalone `vanish imgui.rar` recreation (C++20 / Win32 / DX11).
The previous Evalate menu renderer (`evalate_gui.cpp`, `evalate/widgets.*`,
Evalate fonts and atlas) is removed from the build and deleted; its historical
reference data stays under `migration/evalate-reference` and
`migration-backup` only as provenance.

## Files

- `src/menu/vanish_gui.cpp` — the `Menu::*` contract from `src/core/menu.h`:
  main window, header drag bar, dock, module cards, configs (profiles and
  friends), profile page, visuals preview, search, HUD panels, layout
  persistence.
- `src/menu/menu_widgets.h/.cpp` — Vanish palette, runtime accent, fonts,
  labels, toggles, sliders, range sliders, choice dropdowns, multi-select
  dropdowns, color rows, bind cells, text fields, buttons, scroll areas and
  the hit-rect registry that the GUI tests read.
- `src/menu/menu_icons.h/.cpp` + `third_party/nanosvg` — seven Lucide (ISC)
  icons (aperture, person, grid, file-clock, settings, siren, search) parsed
  once from embedded SVG source into draw-list strokes.
- `src/menu/menu_fonts.h`, `src/menu/Inter-LICENSE.txt` — embedded Inter 4.1
  Regular (18 px), Medium (20 px) and SemiBold (24 px) with Cyrillic glyphs.
- `src/core/client.cpp/.h` — module/setting model, options, profiles, friends,
  schema-2 persistence (see `VANISH-GUI.md` only for the interface; the model
  lives in `client.*`).
- `src/preview/main_win32.cpp` — interactive DX11 host and `--capture` mode.

Look: black base `#000000`, cards `#0d0d0d`, raised surfaces `#1a1a1a`, lines
`#1f1f21`, muted `#8b8b96`, text `#cdcdd6`, white `#f5f5f7`; 12 px cards with
16 px padding; 24 px titles, 18 px subtitles; header bar with the active
section name and an `RALT` keycap; dock with an animated expanding active tab
and icon-only inactive tabs.

## Contract and behaviour

`Menu::Init`, `Frame`, `Shutdown`, `SetInGame`, `SetVisible`, `IsVisible`,
`ToggleHud`, `SafeMode`, `SetSafeMode`, `ClearColor`, `RequiredSize`,
`SetWindowPositions`, `DebugOpen`, `DebugVisual`, `DebugSearch`.

### Windows, scale, layout

- Main window 990x800; content area 958x644 at (16, 84); dock at y = 728
  (four chips + separator + profile chip); footer wordmark at (16, 774) and
  the search chip at (802, 760), 172x28. Viewport reference is 1300x840
  (`RequiredSize(scale)` returns `1300*s x 840*s`).
- Frame scale is `max(0.25, min(max(appScale, previewScale), fit))` where
  `fit = min(display.x / 1300, display.y / 840)`, `appScale` is the client
  option `scale` (0.80..1.50, step 0.05) and `previewScale` is
  `defaultScale / 100` only when `Menu::Init` receives a value above 100.
  The game calls `Menu::Init(100)`; `MenuPreview` passes the monitor-fit scale
  so its framebuffer is filled at 125/150/175/200 %.
- `ui/layout.json` under the active config folder stores version 2:
  `{"version": 2, "menu": [x, y]}` in design units. It is loaded on init and
  multiplied by the runtime scale on the first frame; the menu writes it when
  a drag ends and on `Menu::Shutdown`. `SetWindowPositions(x, y)` overrides
  the pending anchor with live pixels. Invalid layout files are ignored.
- Header drag: dragging the 958x52 bar moves the menu (clamped to the
  viewport) and saves the layout on release.

### Dock and tabs

`TabCount = 5`:

| index | chip id | label | content |
| --- | --- | --- | --- |
| 0 | `nav.0` | Бой | modules in categories `combat` |
| 1 | `nav.1` | Визуал | ESP / Nametags / HUD workspace |
| 2 | `nav.2` | Разное | modules in categories `misc` and `movement` |
| 3 | `nav.3` | Конфиги | profiles and friends |
| 4 | `nav.panel` | Профиль | profile page (siren icon) |

The profile chip is a regular dock tab (there is no separate settings side
panel and no separate settings window). Content fades/slides on section
change using the `animation` option (10..250 ms, default 120). Empty
categories still render their shared scroll area.

### Module cards and settings

- `DrawModules` places all visible cards of a category in a two-column
  bucket layout inside one `ContentArea` (a single shared vertical scroll
  for the whole tab; cards never scroll individually and there is no column
  count setting).
- A `ModuleCard` shows the module title, a toggle (top right), the
  description, a divider, the bind cell (`Клавиша модуля`) and one row per
  setting. Card height is `CardChrome + body - RowGap + CardBottom`.
- Row types and heights: toggle 34, slider 54, range 54, choice 44, color 40,
  text 70, bind 44, multi-select 44; row gap is 10.
- Bind cells (`BindRow`, also used for KeyPearl's `activateKey`): click to
  capture (`Нажмите клавишу`), press a key to assign; Esc cancels capture;
  right-click clears. Profile hotkeys fire only while the menu is hidden and
  not in safe mode.
- Choice (`ChoiceRow`) and multi-select (`MultiRow`) dropdowns are custom
  combos: 34 px field with rounded 8 px highlight and an accent border while
  open, a popup with 10 px rounding, 30-32 px rows, raised hover (or accent
  tint for the selected option), check mark and immediate close on pick.
  Popup ids are `options`, `items` and `picker`.
- Sliders and range sliders quantize by the option step and show the current
  value (or `min - max`) in a value chip on the right; the range slider picks
  the nearest handle. Color swatches open the ImGui picker popup.
- Text fields are single-line inputs with a dark frame and accent border
  while active.

### Configs tab

- Two cards side by side (height 247): `Профили` with a name field,
  `Сохранить` / `Загрузить` buttons and the latest status line; `Друзья` with
  a nickname field, `Добавить` and a hint line.
- Below them, two columns of rows: saved profiles (load button + delete
  button with a confirmation popup `confirm`) and friends (delete button).
  Empty lists show muted captions.
- Profiles: `Client::App::Save/Load/Remove`, names 1-40 chars `[A-Za-z0-9_-]`.
- Friends: `app.friends` (case-insensitive unique, 1-32 printable chars),
  stored in profile schema 2 under `friends`; TriggerBot and AimAssist skip
  targets that are friends. `Stream Bypass` state is saved/loaded with the
  rest of the modules.

### Profile page (`nav.panel`)

- Full-width 160 px banner: accent-tinted panel, decorative discs clipped to
  the banner shape, avatar circle with person icon, the Windows `USERNAME`,
  `MinecraftUI User`, a `Lifetime` chip and a `Профиль: <name>` chip; on the
  right `Subscription` / `Lifetime` / `v1.0.0` / `MinecraftUI`.
- Two cards below: `Interface` (`Масштаб меню` = `scale`, `Акцентный цвет` =
  `accent`, `Длительность анимации` = `animation`, `Автосохранение пресета` =
  `autosave`) and `Information` (`CPU`, `RAM`, `GPU` from `SystemInfo`).
- Hit rects: `profile.banner`, `profile.scale/accent/animation/autosave`,
  `profile.info.cpu/ram/gpu`.
- Legacy options `theme`, `shadows`, `language` remain in the model for
  profile compatibility but are not shown.

### Visuals workspace

- Three chips `visual.tab.0..2` (`ESP`, `Nametags`, `HUD`) on top of the
  shared scroll area.
- Below: the selected module's `ModuleCard` on the left and the `PreviewCard`
  (`visual.preview`) on the right. Row height is
  `max(ModuleCardHeight, 470)`, preview height is `min(rowHeight, 520)`:
  ESP and Nametags use 470 px rows, HUD uses a 721 px card next to a 520 px
  preview.
- Preview layout: title `Превью`, subtitle, divider, then a black canvas with
  the mannequin (`DrawMannequin` from explicit `top`/`ground`) and the caption
  `Manage elements` at the bottom.
  - ESP section: nametag stack (armor, HP/ping, name) at the top of the
    canvas, ESP box around the mannequin (2D / corners / 3D volume, thickness,
    box color), distance label and an `ON`/`OFF` chip.
  - Nametags section: nametag stack honoring `health`, `ping`, `armor`,
    `background`, plus held items below the feet honoring `hands`.
  - HUD section: the nametag stack is omitted; the watermark panel is drawn
    top-left (`<label> | RALT`, clock, FPS, frame time according to the
    enabled elements) and the KeyBind List panel top-right; the mannequin is
    centered below them.
- Module settings: `esp` (players, mobs, mode, volume, boxColor, thickness,
  maxDistance), `nametags` (health, ping, armor, hands, background,
  maxDistance), `hud` (elements multi-select, seconds, format24, prefix,
  label, x, y, keys_x, keys_y, scale, background, color).

### HUD panels

- `##hud_hud` (watermark/clock/FPS panels) and `##hud_hud_keys` (KeyBind
  List) are separate no-background ImGui windows positioned by the percent
  options `x/y` and `keys_x/keys_y`, clamped to the viewport, drawn before
  the main window and with `BringWindowToDisplayBack` so the opaque menu
  covers them.
- While the menu is visible an uncovered HUD panel can still be grabbed and
  dragged; dragging writes the percentage options. While the menu is hidden
  the panels are not interactive (and F8 toggles the HUD module). The
  KeyBind List never lists modules hidden from the GUI.
- `Menu::ToggleHud` flips the `hud` module on/off; `F8` is handled by the
  game runtime.

### Search

- Alt+T (while the menu is visible and not in safe mode) or the footer chip
  `ALT+T Поиск` toggles the search overlay; Esc closes it, and clicking
  outside the overlay (but not on the chip) also closes it.
- The overlay (`search.window`, 520x408, centered) has a focused query field
  (`search.query`, hint `Введите название...`), a results list of at most 10
  rows plus `+N ещё`, and a footer hint. Up/Down moves the selection,
  Enter or a click opens the result: it switches to the result's tab (and
  visual section for visuals modules), resets the content transition and
  closes search. The query is matched case-insensitively (Cyrillic included)
  against module label, description, id, tab name and setting labels.
- Empty states: `Начните вводить запрос` / `Ничего не найдено`.
- Hidden modules never enter the search index.
- `Menu::DebugSearch(query)`: opens the overlay and optionally pre-fills the
  query (used by tests and `MenuPreview --query/--search`).

### Stream Bypass visibility

`Client::HiddenFromGui` keeps `stream_bypass` out of module cards, search,
hotkeys, binding capture and the HUD keybind list. Its module, runtime and
saved profile state stay intact (profiles still save/load it and it keeps
running).

### Debug entry points

- `Menu::DebugOpen(what)`: `0` combat tab; `1..4` combat tab; `5` visuals
  tab, ESP section; `6` configs tab; `7` profile page; `8` combat tab. Always
  shows the menu, closes search and resets the content transition.
- `Menu::DebugVisual(section)`: shows the menu on the visuals tab with the
  given section (0..2) and resets the content transition.
- `Menu::Shutdown` saves dirty layout and autosaves dirty state when enabled,
  stops the runtime, flushes the background writer, and releases fonts and
  NanoSVG icons.

## Runtime notes

- The menu does not require a JVM: `Visuals::Frame()` connects through the
  non-throwing `Jvm::TryConnect()`, while combat modules use `Jvm::Connect()`.
  The overlay (ESP/Nametags/HUD) renders from the game's OpenGL swap hook.
- `Client::App::Tick()` autosaves dirty profiles on a background writer;
  `FlushWrites()` runs before synchronous saves/loads/removals and on unload.

## Preview

`MenuPreview.exe` is an interactive DX11 host (title `Vanish UI Preview
[Right Alt]`); no game is required.

- `MenuPreview.exe --capture` renders 60 frames, applies the debug page and
  writes `vanish-preview.bmp` next to the working directory, then exits
  (exit code 2 if the capture failed).
- `--page N` selects the `DebugOpen` page (default 1; `--capture-menu` selects
  0). `--section N` selects a visuals section (0 ESP, 1 Nametags, 2 HUD).
  `--query <text>` opens search with that query; `--search` opens search
  empty. Example: `MenuPreview.exe --capture --page 5 --section 2`.
- Set `MCUI_CONFIG_DIR` to isolate profile and layout files so captures do
  not depend on the user's real profile.

## Build and tests

```
cmake -S source -B build -G "Visual Studio 17 2022" -A x64 -DMCUI_BUILD_PREVIEW=ON
cmake --build build --config Release --target MinecraftUI MenuPreview MinecraftLauncher
cmake -S source/tests/gui -B build-tests/gui -G "Visual Studio 17 2022" -A x64
cmake --build build-tests/gui --config Release
build-tests/gui/Release/DragCheck.exe
```

`DragCheck` drives real ImGui input events headlessly with
`MenuUi::SetRecording(true)` and checks both the `Client::App` model and the
recorded hit rectangles (`window.main`, `main.drag`, `nav.0..2`,
`nav.panel`, `search.open`, `search.window`, `search.query`,
`search.<module>`, `<module>.card/toggle/bind`, `<module>.<setting>`,
`profiles.*`, `friends.*`, `profile.*`, `visual.tab.0..2`,
`visual.preview`; `stream_bypass.*` must be absent). It covers:

- layout v2 save/load (including fractional-scale reload), menu dragging and
  clamping;
- the profile page (banner and both cards, no side panel);
- single shared tab scroll;
- HUD z-order and bounds: HUD panels sit behind the opaque menu, remain
  draggable when uncovered and visible, are not interactive while the menu
  is hidden, clamp to the viewport and persist percentages;
- module cards, bind capture (assign/Esc/right-click clear), dropdown popups
  (choice and multi-select), sliders/ranges/colors/toggles;
- visuals workspace (section chips, card/preview heights, preview switches);
- profile save/load/delete, friend add/remove and persistence;
- search via Alt+T and the footer chip, query filtering, selection and
  activation;
- hidden Stream Bypass state round-trip (never shown, still saved);
- fitted scale at several viewports and sizes.

Other suites (run from the project root, PowerShell):

```
powershell -NoProfile -ExecutionPolicy Bypass -File source/tests/settings/run-tests.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File source/tests/unload/run-tests.ps1 -DllPath build/Release/MinecraftUI.dll
powershell -NoProfile -ExecutionPolicy Bypass -File source/tests/manualmap/run-tests.ps1 -LauncherPath build/Release/MinecraftLauncher.exe
powershell -NoProfile -ExecutionPolicy Bypass -File source/tests/jni/run-tests.ps1 -JavaHome "<JDK 21+>"
```

Validation 2026-12-19: Release MSVC x64 build of `MinecraftUI.dll`,
`MenuPreview.exe`, `MinecraftLauncher.exe`; `DragCheck` PASS; settings,
unload, manualmap (both TLS scenarios, `image stayed mapped and headers
stayed wiped`) and JNI suites PASS. Clean-profile DX11 captures inspected at
1950x1260 (scale 1.5 preview): combat, visuals (ESP, Nametags, HUD), misc,
configs, profile, search and search-query states — HUD panels stay under the
menu, preview nametag tags clear the card header, HUD preview panels do not
overlap the mannequin, banner discs stay inside the banner. Live Minecraft
gameplay was covered by the JNI and OpenGL fixtures, not by an automated live
session.

This is an approximate recreation of the Vanish reference layout, not a
pixel-verified copy of the donor: Inter and Lucide geometry are visual
candidates, and Russian captions follow the client's own module metadata.
