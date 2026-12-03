# Repository Guidelines

## Project Structure & Module Organization

The root `CMakeLists.txt` is an ESP-IDF wrapper; `main/` is a small placeholder component. The firmware apps are `launcher/`, `retro-core/`, and `gbsp/`, built and packaged by `rg_tool.py`. Shared Retro-Go drivers, UI, storage, and board targets live in `components/retro-go/`; codec support is in `components/espressif__esp_codec_dev/`. Build and image helper scripts are in `tools/`. Assets, themes, game artwork, and reference material are under `assets/`, `themes/`, `game/`, and `docs/`.

## Build, Test, and Development Commands

Use ESP-IDF **v6.1.1** with the `esp32s31` target. From the repository root:

```sh
. "$IDF_PATH/export.sh"
export RG_BUILD_DIR="$PWD/build/idf611"  # keep the build path ASCII-only
idf.py -B "$RG_BUILD_DIR" set-target esp32s31
idf.py -B "$RG_BUILD_DIR" build           # build and package the full image
idf.py -B "$RG_BUILD_DIR" rg-build-apps   # build apps without packaging
idf.py -B "$RG_BUILD_DIR" rg-image        # package the full image
idf.py -B "$RG_BUILD_DIR" flash           # flash the full image
idf.py -B "$RG_BUILD_DIR" rg-monitor      # open the serial monitor
```

There is no repository-wide unit-test runner. CI performs repository and tracked-artifact checks; firmware changes should at least pass the full build. For hardware changes, record the DNESP32S31 board and validation steps in the pull request.

## Coding Style & Naming Conventions

Match the surrounding C/C++ style: four-space indentation, function and variable names in `snake_case`, and uppercase macros/config symbols. Python tools use four spaces and standard-library conventions. Keep changes within the existing app, component, or board-target boundary; no repository-wide formatter or linter is configured.

## Commit & Pull Request Guidelines

Recent commits use short, imperative, sentence-case subjects, such as `Fix GitHub media links`; no strict prefix convention is established. Pull requests should describe the change, list build or hardware checks, and link related issues when applicable. Include screenshots for UI or artwork changes. Do not add generated build outputs, local `sdkconfig` files, ROMs, or archives; only include game content when redistribution rights are clear.
