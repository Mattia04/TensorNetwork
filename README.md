# Tensor Network

A tensor network contraction engine in C++23.

## Requirements

- A C++23 compiler (Apple clang or GCC), CMake ≥ 4.3, Ninja or Make.
- A python environment, required: [uv](https://docs.astral.sh/uv/).

### First time installation

Before compiling anything, you must sync the python environment since it contains the dependencies for .clang-format and .clang-tidy.

In the `analysis/` folder run:

```shell
uv sync
```

## Build and run

```shell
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

Profiles go to `profiles/`. To draw the newest one in `analysis/figures/profiles/`:

```shell
uv run --project analysis python analysis/plot_profile.py
```

Details in [docs/design.md](docs/design.md).

## Repository layout

```
.
├── include/tn/          headers
├── src/                 library sources (tn_core)
├── sim/
│   └── main.cpp         the program
├── tests/               doctest tests
├── analysis/            Python environment: plots, checks, style tools
│   ├── plot_profile.py  draws the figures of one profile
│   ├── pyproject.toml   Python version, dependencies, ruff rules
│   └── uv.lock          exact versions of every dependency
├── docs/
│   └── design.md        builds, components, coding style
├── hooks/               git hooks: pre-commit checks
├── CMakeLists.txt       build definition
├── CMakePresets.json    presets
├── LICENSE              terms of use
├── .gitignore           files kept out of the repository
├── .clang-format        C++ style enforcement
└── .clang-tidy          C++ style enforcement
```

## Rules

- Enable the hook once per clone: `git config core.hooksPath hooks`. It runs the tests before every commit.
- The only libraries allowed for the C++ code are BLAS, LAPACK and Armadillo, plus everything in the stdlib.
- New behaviour comes with a test.
- Timings come only from the `simulation` build.
