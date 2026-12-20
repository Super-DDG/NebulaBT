# Contributing to NebulaBT

Thanks for your interest! NebulaBT is a young project and every kind of
contribution helps: bug reports, documentation, examples, and code.

## Getting started

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cd build && ctest --output-on-failure
```

Use C++17 and CMake 3.16 or later. The vendored BehaviorTree.CPP 4.11
build needs no network. With CMake 3.21+ use these shortcuts.

```bash
cmake --preset dev
cmake --build --preset dev -j4
ctest --preset dev
```

## Coding conventions

Use PascalCase for types and enum values, camelCase for functions, snake_case
for local variables, trailing underscores for private members, kPascalCase for
constants, and snake_case for file names. Preserve existing public names.
Document ownership, cancellation, threading and failure contracts in English
Doxygen comments. Explain invariants at lock and callback boundaries.

Format changed C++ code with clang-format 18. Run clang-tidy 18 with
`-p build/dev` after configuring. Avoid unrelated mechanical churn.
Keep domain adapters outside the runtime. See [architecture](ARCHITECTURE.md)
and the [roadmap](ROADMAP.md).

For releases, update the project version, prerelease suffix and
`include/nebulabt/version.hpp` together. Configure checks all components.
Validate the installed target with `tests/install_consumer` before tagging.

## Ground rules

1. **Run CTest and validate changed trees with their registered actions.**
   Tree files and packs are validated at load time on purpose — if your
   example ships a broken tree, the build should say so, not the robot.
2. **Design changes need an ADR.**
   Significant decisions (new subsystems, API shape, semantics) are recorded
   in `docs/adr/ADR-NNN-title.md` before or with the implementation. Look at
   ADR-001..003 for the format: context → decision → consequences.
3. **C++17 only.** No coroutines, no C++20 features. The callback-continuation
   node API (ADR-002) is the async story — don't reintroduce polling.
4. **Don't modify BehaviorTree.CPP.** It is a package dependency (ADR-001).
   Framework-level needs go into the NebulaBT layer.
5. **SemVer discipline.** Anything promised in a public header is API.
   Prefer under-promising; never break silently.
6. **Tests travel with features.** New nodes need at least: happy path,
   failure path, cancel/halt behavior. Look at `tests/test_core.cpp` for the
   pattern (plain asserts, no test framework dependency).

## Areas that especially need help

- More industry examples (game AI, backend services) for `examples/`
- A self-hosted web visualizer for `explain()` reports (Groot2 is closed
  source — see DESIGN.md §strategic weakness)
- Python bindings behind the C ABI boundary
- Windows/macOS CI

## Reporting bugs

Open an issue with: what you submitted, what you expected, what happened,
and (crucially) the output of `nebula explain <journal>` if you have a
journal — structured failures are exactly what makes NebulaBT debuggable.

## License

By contributing you agree that your contributions are licensed under
Apache-2.0, the project license.
