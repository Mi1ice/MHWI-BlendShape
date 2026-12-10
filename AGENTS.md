# Repository Guidelines

## Project Structure

- `runtime/src/` implements the Windows D3D12 equipment blend-shape DLL. `runtime/include/` exposes its C API, and `runtime/data/packed-equipment.txt` indexes stock equipment models.
- `panel/` hosts the in-game ImGui client and builds `facial_expression/` into the Panel DLL. `FaceHairToggle/` is an independently built plugin for hiding the player's base face and hair.
- `tools/` contains the equipment indexer and shape validator. `examples/` provides a C++ API client and sample `.mhwishape` files. Regression cases live in `runtime/test/`, `panel/test/`, and `tools/test/`. Runtime fixtures are under `runtime/test/fixtures/`.

## Development scope

Deliver the smallest complete change that meets the current requirement and can be verified independently. Use research directions, candidate signals and architecture documents to guide approved work. Reuse existing implementations. Add abstractions, configuration or supported cases when a concrete need calls for them. Record new needs for separate assessment.

## Architecture and contracts

- Follow the [module boundaries](docs/architecture/Overview.md) when changing dependencies. Keep mesh evidence, base weights, temporary overrides and draw validation in Runtime. Keep facial semantics, target eligibility and binding policy in Facial Expression.
- For changes to pose sampling, signal validity, mapping or binding lifetime, follow the [facial expression architecture](docs/architecture/FacialExpression.md) and [semantic and retargeting standard](docs/standards/FacialExpression.md).
- For changes to a public equipment call, keep the [API contract](docs/API.md), SDK header and export table in sync.

## Build and Run

Run these commands from the repository root in a Visual Studio x64 Developer PowerShell with the Windows SDK installed.

- `./runtime/build-equipment.ps1` builds `build/equipment/MHWI-BlendShape.dll` and prints its SHA-256 hash.
- `./panel/build.ps1 -Dependencies $deps` builds the panel and runs its preview regression. See [panel/README.md](panel/README.md) for the required ImGui and SafetyHook versions and directory names.
- `./FaceHairToggle/build.cmd` builds the standalone toggle DLL under `FaceHairToggle/build/`.

For the in-game chainmail smoke test, follow the [README](README.md) installation steps for Stracker’s Loader and DirectX 12. Open the panel with **Del** and move `up` from 0 to 1 and back to 0.

## Coding Style

Use four-space indentation and match nearby code. The runtime targets C++17, and its MSVC build treats `/W4` warnings as errors (`/WX`). Use `snake_case` for runtime helpers and Python tests. Preserve the `MHWI_` prefix for public API names and keep `runtime/equipment.def` aligned with `runtime/include/equipment_api.h` when changing exports.

## Testing

Run `./runtime/test/run-offline.ps1 -Chunk $chunk -Runtime ./build/equipment -Output ./build/test` after building the runtime. Set `$chunk` to an extracted stock asset root containing `pl/`. The script runs standalone C++ tests and Python checks. Set `-Python` to a specific interpreter if needed. Draw checks default to WARP. Add `-Hardware` for an additional hardware draw check. Name new cases after the behavior they cover, such as `equipment_draws.cpp`.

For rendering changes, verify actual in-game draws. When all effective weights are zero, check that the original geometry is drawn. After a temporary override is released or expires, check that subsequent valid draws use the applicable base sample, including a non-zero base value. Verify request acceptance, base-weight readback and actual drawing separately. Record the game build, tested DLL hash, equipment, and draw passes.
