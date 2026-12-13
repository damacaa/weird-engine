# AGENTS.md

## Build

```bash
# Native (host) build with examples
cmake -B build -DWEIRD_ENGINE_BUILD_EXAMPLES=ON
cmake --build build

# Run the main example
./build/examples/sample-scenes/WeirdSamples
```

Optional regression tests run without opening a window:

```bash
cmake -B build -DWEIRD_ENGINE_BUILD_TESTS=ON
cmake --build build --target WeirdTests
ctest --test-dir build --output-on-failure
```

Individual suites (`WeirdSnapshotTests`, `WeirdShapeTests`, `WeirdUITests`, `WeirdPhysicsTests`, `WeirdSerializationTests`, `WeirdSampleSceneTests`) can also be built and run directly, with an optional test-name filter argument.

For multi-configuration generators, use `--config Debug` when building and `-C Debug` when running CTest.

## AI Agent Guidelines (Token Efficiency & Build Verification)

- **Quiet Builds**: When checking compilation, avoid dumping verbose build progress logs into the context window. Target specific binaries and suppress standard output or filter for errors:
  ```bash
  # Check compilation cleanly without token bloat
  cmake --build build --target <TargetName> > /dev/null
  ```
- **Avoid running heavy tests/simulations unnecessarily**: Do not run long test suites, game simulations, or inference loops after minor UI/shape edits. Verify compilation first; run tests only when explicitly requested or verifying core engine math/logic.
- **Run builds synchronously**: Give build commands enough wait timeout (e.g. 5-10s) so they complete in a single turn without generating redundant background polling messages.

## Code & Design Preferences

- **No backwards-compatibility shims**: Prefer the cleanest single-source-of-truth API over preserving legacy fields, aliases, or forwarding glue. Breaking downstream projects is fine when the new design is objectively cleaner; update in-repo examples/call sites directly.
- **Keep scope tight (no speculative features)**: Implement only what was requested. Do not add unrequested effects, per-scene override plumbing, or extra pipeline branches/modes ("just in case"). When there is a meaningful design fork (e.g. global vs. per-scene, before vs. after UI), ask briefly instead of building both.
- **No repeated code (DRY)**: Never duplicate struct fields, shader logic across `#ifdef` branches, or resource/FBO/define boilerplate. Reuse the primary code path or extract a small helper/table.
- **Focused diffs**: Keep changes strictly scoped to the task; do not bundle unrelated bugfixes or drive-by refactors into the same diff.

## CMake options

| Option | Default | Purpose |
|---|---|---|
| `WEIRD_ENGINE_BUILD_EXAMPLES` | `OFF` | Must be `ON` to build executables in `examples/` |
| `WEIRD_ENGINE_BUILD_TOOLS` | `OFF` | Must be `ON` to build executables in `tools/` |
| `WEIRD_DISABLE_IMGUI` | `OFF` | Strip ImGui (used for muOS build) |
| `WEIRD_TEST_HOOKS` | `OFF` | Enables `WEIRD_AUTO_QUIT_SECONDS` / `WEIRD_SCREENSHOT_FRAME` env vars |
| `WEIRD_ENGINE_ENABLE_ASAN` | `OFF` | AddressSanitizer |
| `WEIRD_ENGINE_ENABLE_ASSERTS` | Debug/RelWithDebInfo | Enables `WEIRD_ASSERT` runtime assertions (abort on violation); disabled in Release |
| `WEIRD_USE_FBDEV_EGL` | `OFF` | fbdev EGL backend for Mali devices (no GBM/KMS) |
| `WEIRD_ENGINE_USE_RUNTIME_ASSETS` | `OFF` | Load shaders/fonts from `./shaders/` `./fonts/` instead of source tree |

The engine automatically exports the `WEIRD_DEBUG` preprocessor macro (`1`) in `Debug` and `RelWithDebInfo` configurations (disabled/undefined in `Release` and `MinSizeRel`). All targets linking `WeirdEngine` inherit this definition. In C++, `WeirdEngine::isDebug` provides a corresponding `constexpr bool`.

## Architecture

- **Engine is a static library** (`libWeirdEngine.a`) built from `src/` + `include/`.
- Three engine modules (all under one target):
  - `weird-engine/` — core: ECS, scenes, input, logging, serialization
  - `weird-renderer/` — OpenGL ES SDF ray-marching renderer, audio (SDL3 stream), shaders, fonts
  - `weird-physics/` — Position-Based Dynamics with SDF collision
- **Examples are separate executables** that `add_subdirectory` the engine root and link `WeirdEngine`. Each has its own `src/`, `include/`, `assets/`.
  - `sample-scenes` → `WeirdSamples` (main demo)
  - `3d-experiments`, `opengl-experiments` — other demos
  - `empty-project` — starter template
- **ServiceProvider pattern**: `Scene` state is highly encapsulated. Game systems should use `ServiceProvider` (passed into update/render loops) to interact with rendering, audio, or physics systems instead of accessing `Scene` internals.
- Entry point for games: `WeirdEngine::start(sceneManager, ...)` in `include/weird-engine.h`.

## Dependencies

- **Git submodules**: SDL3, imgui (init with `git submodule update --init --recursive`; CMake also runs this automatically).
- **Vendored in `third-party/`**: glad, glm, stb, nlohmann/json, KHR.

## Style

- C++20, clang-format (`.clang-format`): **Allman braces, tabs, 120-column limit**, Microsoft base style, pointer-left (`int* p`).
- Run: `clang-format -i <file>` (no project-wide format target).

## Key gotchas

- Shaders and fonts are loaded at runtime from paths baked in at compile time (`SHADERS_PATH`, `FONTS_PATH`, `ASSETS_PATH` macros). The post-build step copies them next to the executable for example projects.
- The `build/` and `build-muos/` directories are separate CMake trees; do not mix them.
- `compile_flags.txt` exists for clangd; it does not drive the actual build.
- The `.vscode/settings.json` enables `WEIRD_ENGINE_BUILD_EXAMPLES=ON` and `WEIRD_ENGINE_BUILD_TOOLS=ON` by default.

## Commit Guidelines

- **Naming Convention**: Prefix all commit messages with the affected module or system name, followed by a colon and a space. Keep the prefix lowercase.
  - Prefix Examples: `scene:`, `core:`, `physics:`, `renderer:`, `examples:`, `tools:`, `core/assert:`
  - Full Example: `physics: add BodyUserData for attaching custom data to rigidbodies`
