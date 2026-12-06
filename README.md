# SILT

A lo-fi channel strip plugin (VST3, AU, Standalone) built with JUCE.

![SILT, compact layout](docs/screenshots/compact.png)

`INPUT → NOISE → DRIVE → TONE → SQUASH → CRUSH → WOBBLE → SPEAKER → OUTPUT`, with one macro (AGE)
that wears the whole chain without touching the stored knob values, 24 factory presets, Match,
Delta, A/B slots and deterministic (seeded, timeline-locked) rendering. The full feature spec, the
review committee's scores and the notes on where the build differs are in [docs/SPEC.md](docs/SPEC.md).

## Build

Needs CMake 3.22+ and a C++20 compiler. Point `JUCE_DIR` at a JUCE checkout, or leave it out to
fetch JUCE from GitHub.

```sh
cmake -S . -B build -DJUCE_DIR=/path/to/JUCE
cmake --build build -j
```

Plugins land in `build/Silt_artefacts/Release/{VST3,AU,Standalone}`. Add
`-DSILT_COPY_AFTER_BUILD=ON` to install them into your user plug-in folders.

## Installers

- **macOS** — `packaging/mac/build-pkg.sh [/path/to/JUCE]` builds a universal (Apple Silicon + Intel)
  binary and writes `dist/SILT-<version>-macOS.pkg`, which offers the VST3, the Audio Unit and the
  standalone app. Unsigned unless `SILT_APP_IDENTITY`, `SILT_PKG_IDENTITY` and `SILT_NOTARY_PROFILE`
  are set (see the script header).
- **Windows** — on a Windows machine with Visual Studio 2022, CMake and Inno Setup 6:
  `pwsh packaging/windows/build-installer.ps1` writes `dist\SILT-<version>-Windows.exe` (VST3 and
  standalone, 64-bit).
- **Both, without a Windows machine** — `.github/workflows/installers.yml` builds both installers on
  GitHub Actions (run it from the Actions tab or push a `v*` tag) and attaches them as artifacts.

## Tests

```sh
./build/silt_claims            # every measurable claim in the spec (latency, nulls, foldback, loudness, AGE, presets, CPU)
./build/silt_snapshot shots    # state round trip, and renders the editor to PNG without a host
```

## Layout

- `Source/dsp` — the engine, header-only and JUCE-free (`Engine.h` is the entry point).
- `Source/Parameters.h` — the frozen parameter table; `Source/Presets.h` — factory presets.
- `Source/PluginProcessor.*`, `Source/PluginEditor.*` — the JUCE plugin and its editor.
- `design/` — the raster skin (`assets/*.png`), layout notes and tokens the editor is built from.
