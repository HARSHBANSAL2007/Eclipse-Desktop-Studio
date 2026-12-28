# Eclipse widget presets

In **Widgets → Import / export**, export the selected widget as a template or export the full desktop layout. Import a desktop layout to replace its widgets, or add a template to keep the current layout. Imported layouts keep the current module’s enabled state. Eclipse stores its own layout in `widgets.eclwidget` in the active profile.

`.eclwidget` is UTF-8 without a byte order mark. The first line is `ECLIPSE-WIDGETS 1`. Each subsequent line is a space-separated record. Text fields use double quotes, with `\` escaping a literal quote or backslash. Colors are decimal `0xRRGGBB` values represented as base-10 integers. Coordinates and sizes use device-independent pixels. The layout line precedes the widgets, and each element belongs to the preceding widget. Later elements draw above earlier ones.

```text
ECLIPSE-WIDGETS 1
L enabled snapToGrid sampleSeconds
W "name" "monitorId" x y width height rotation style material accent background gradientEnd opacity cornerRadius hidden topmost clickThrough hideInFullscreen
E type x y width height fontSize opacity alignment glow group hidden chart textColor "content" "font"
```

Eclipse 0.10.1 also accepts `fontWeight readout "format"` after the font name. An omitted extension uses the original defaults. Font weights run from 100 through 900. Readout `0` uses the standard widget layout, `1` shows a single value, and `2` draws a compact horizontal bar. Clocks and dates use Windows format strings, such as `HH:mm:ss` and `dddd, d MMMM`.

Eclipse 0.10.2 can append `textCase letterSpacing digitSpacing digitColor "fontFile"` after that extension. Text case is `0` for unchanged, `1` for uppercase, or `2` for lowercase. Spacing uses device-independent pixels. The value `16777216` for `digitColor` uses the normal text color. The optional font file is a local TrueType or OpenType asset.

- **Flags** use `0` or `1`. `hidden` controls the checkbox in **Loaded widgets**. The legacy `topmost` flag is accepted for older files and saved as `0`. Widgets stay on the desktop. A blank monitor ID uses the primary display. When a saved display is unavailable, its widget falls back to the primary display. Choose a new display in **Placement** to update the saved assignment.
- **Styles** use `0` through `7` for Minimal, Glass, Cyberpunk, Monochrome, Neon, Futuristic, Automotive and Custom respectively.
- **Materials** use `0` for transparent, `1` for solid, `2` for gradient, and `3` for glass.
- **Element types** use `0` through `21` for text, local image, shape, digital clock, analog clock, date, calendar, countdown, stopwatch, CPU, GPU, memory, disk, network, battery, uptime, media, lyrics, audio visualizer, shortcut, system and weather respectively.
- **Alignment** uses `0` for left, `1` for center, and `2` for right. **Chart** uses `0` for number, `1` for bar, `2` for gauge, and `3` for history. For audio, gauge selects the circular visualizer, history selects the waveform, and the other values select spectrum bars.

The format references local image and shortcut paths. It does not bundle assets. Move those files separately and update their paths after importing on another PC. Web shortcuts accept HTTP and HTTPS. Executable and `.lnk` shortcuts ask for confirmation when clicked. Presets cannot run scripts or launch programs on import. Weather coordinates are cleared on import and must be entered again locally. The weather service receives the coordinates of the first visible widget with a configured location.

Eclipse accepts up to 24 widgets per file, 16 elements per widget, and a 1 MiB file size. Unknown record types and invalid references are rejected. Normal updates use a separate temporary file before replacing the saved layout.

## Eclipse skin packages

Use **Import / export → Export skin package with images** to save the selected skin as `.eclskin`. The package includes its editable layers and local PNG, JPEG or BMP images. Fonts are referenced by installed family name. On import the skin starts on the primary display and its images are copied into Eclipse’s profile. Weather coordinates and local shortcut targets are omitted from shared packages.

The binary file starts with `ECLIPSE-SKIN 1` and a newline. The next line holds the byte length of the embedded `.eclwidget` document and the image count, separated by a space. Immediately after the document, each image has a header with its zero-based layer index, image type (`P`, `J` or `B`) and byte length, followed by a newline and that many bytes. Up to 16 images are allowed, with a 4 MiB limit per image and a 16 MiB package limit.

## Rainmeter imports

Open **Skin gallery → Import Rainmeter skin**, then browse or paste the path to the `.ini`. Eclipse creates an editable skin from supported String, Image and horizontal Bar meters. It supports bounded local `.inc` files inside the skin folder, chained meter styles, arithmetic on numeric positions and sizes, relative positions, and local `#@#` resources. Imported hardware readouts use Eclipse’s own counters. Keep imported images and fonts in their original resource folder. An Eclipse skin package embeds its images and references fonts by family name.

The compatible media layout uses Eclipse’s Windows media session for track information, playback and seeking. Lua, third-party plugin execution, arbitrary formulas, Rainmeter actions, `.rmskin` installers and remote images are outside the importer’s scope. [Rainmeter skin structure](https://docs.rainmeter.net/manual/getting-started/skin-anatomy/) · [String meters](https://docs.rainmeter.net/manual/meters/string/) · [General meter options](https://docs.rainmeter.net/manual/meters/general-options/index.html)
