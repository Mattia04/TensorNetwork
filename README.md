# Tensor Network

A tensor network contraction engine in C++23.

## Requirements

- A C++23 compiler (Apple clang or GCC), CMake ≥ 3.25, Ninja or Make.
- A python environment, recommended: [uv](https://docs.astral.sh/uv/).

## Build and run

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset simulation && cmake --build --preset simulation
./build/simulation/tn
```

| Preset | Usages |
|---|---|
| `debug` | checking code correctness |
| `simulation` | real runs, with timing per scope |
| `simulation-noprofile` | real runs with zero profiling overhead |

Builds go to `build/<preset>/`.

Profiles go to `profiles/`. Details in [docs/design.md](docs/design.md).

## Repository layout

```
.
├── include/tn/          headers
├── src/                 library sources (tn_core)
├── sim/
│   └── main.cpp         the program
├── tests/               doctest tests
├── analysis/            Python environment: plots, checks, style tools
├── docs/
│   └── design.md        builds, components, coding style
├── hooks/               git hooks: pre-commit checks
├── CMakeLists.txt       build definition
├── CMakePresets.json    presets
├── .clang-format        C++ style enforcement
└── .clang-tidy          C++ style enforcement
```

## Rules

- Enable the hook once per clone: `git config core.hooksPath hooks`. It runs the tests before every commit.
- The only libraries allowed for the C++ code are BLAS, LAPACK and Armadillo, plus everything in the stdlib.
- New behaviour comes with a test.
- Timings come only from the `simulation` build.
