# Code Design

## Builds

One code base, two builds, selected by CMake preset.

| | debug | simulation |
|---|---|---|
| Purpose | correctness | real runs and timing |
| Presets | `debug` | `simulation` (profiling on), `simulation-noprofile` (profiling off) |
| Optimisation | `-O0 -g` | `-O3 -g -fno-omit-frame-pointer`, `-march=native` / `-mcpu=native` (arm64), `NDEBUG` |
| Runtime checks | `TN_ASSERT`, AddressSanitizer, UndefinedBehaviorSanitizer, standard library bounds checks | none |
| Warnings | `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wnull-dereference -Wdouble-promotion` | `-Wall -Wextra -Wpedantic` |
| Static analysis | clang-tidy on every file | none |
| Tests | built | not built |

`CMAKE_BUILD_TYPE=Debug` gives debug, `Release` gives simulation; any other type fails at configure.

Profiling is the CMake option `TN_PROFILE` (default ON) and exists only in simulation, because debug
timings are distorted by sanitizers and `-O0`: configuring debug with `TN_PROFILE=ON` fails.

## Build mode in code

`include/tn/build_info.hpp` lets code ask which build it is in:

```cpp
enum class BuildMode : std::uint8_t { debug, simulation };
inline constexpr BuildMode build_mode;
inline constexpr bool checks_enabled;     // true in debug
inline constexpr bool profiling_enabled;  // true in simulation with profiling on
constexpr std::string_view build_mode_name() noexcept;
```

Header-only: everything is a compile-time constant. Defining both `TN_CHECKS` and `TN_PROFILE` is a
compile error.

## Assertions

`TN_ASSERT(condition, message)` (`include/tn/assert.hpp`)
- debug: if the condition is false, prints
  `TN_ASSERT failed: <condition> - <message> at <file>:<line>` and aborts;
- simulation: the condition is never evaluated and leaves nothing in the binary.

Note: conditions must have no side effects, so removing them cannot change results.

## Profiler

`TN_PROFILE_SCOPE("name")` (`include/tn/profile.hpp`) times the rest of the enclosing block.
With profiling off the macro is empty, leaving zero overhead. The profiler itself (`src/profile.cpp`, in
`tn_core`) is always compiled, so the debug tests cover it.

- The name must be a string literal without `,`, `;`, `"` or newlines; anything else does not
  compile, in any build.
- Each scope costs about 45 ns (`simulation`, Apple M-series), so do not use it for shorter operations.
- Self time is the time a scope spends outside directly nested scopes. A recursive run is not a separate
  run: only the outermost one is counted and gives the total time, while self time includes the recursive
  runs' own work, also when they were called through another scope.
- Safe under OpenMP threads and MPI ranks; GPU timings can be added without changing the interface.
  A scope outside parallel regions measures wall time; inside, each thread times its own runs. A scope
  must end on the thread that started it, so none may span a suspension point of an untied OpenMP task.
- At exit each rank writes `<folder>/profile_rank<rank>.csv`, one row per scope and thread; a run that
  timed nothing writes nothing. `<folder>` is `profiles/<start time in UTC>_<process id>` at the repository
  root, or the one given with `--profile-out` (`tn::profile::set_folder`), created at startup; rank 0 prints
  its full path. A folder that cannot be written to, or already has a profile, fails before the run. Under
  MPI all ranks use the same folder; `tn::profile::set_rank` sets the rank.
- Columns: `thread,scope,parents,count,total_s,self_s,mean_s,stddev_s`; `parents` are separated by `;`,
  `stddev_s` is the sample standard deviation. Rank 0 also prints the ten scopes with the most self time,
  summed over its threads, to stderr.

### Figures

`analysis/plot_profile.py [folder]` reads every rank's CSV in the folder of one run (default: the newest in
`profiles/`) and writes these SVGs to `analysis/figures/profiles/<folder name>/`:

| File | Shows, per scope |
|---|---|
| `breakdown.svg` | self time summed over threads, and its share; the longest scopes that together reach 80% are highlighted |
| `nesting.svg` | total time summed over threads, split into own work and nested scopes, as a call tree |
| `balance.svg` | self time of each thread divided by the scope's mean, the slowest thread, and max / mean (1 is perfect balance); only scopes that several threads ran |
| `run_times.svg` | mean and standard deviation of one run, on a log scale; runs under 4.5 µs, where the timer costs more than 1%, are marked |

- A scope that waits for other threads counts the wait as its own work.
- `balance.svg` shows that a thread is slower, not why: more work and a slower core look the same. Threads
  that never ran a scope are not in its mean, and imbalances in opposite directions at different moments
  cancel out.
- A scope with several parents is drawn once, under the first one in the CSV, with its time from all of them.

## Program

`sim/main.cpp` builds the main executable `tn`, used for the simulations or debugging.

### CLI options

| Option | Effect |
|---|---|
| `-h`, `--help` | prints the options |
| `-v`, `--version` | prints the build mode and whether profiling is on |
| `--profile-out <dir>` | writes the profile to `<dir>` (relative to the working directory) instead of `profiles/<start time>_<process id>`; a `<dir>` starting with `-` needs `./` in front; ignored with profiling off |

## Tests

doctest v2.5.3, on the debug build only, downloaded by CMake `FetchContent` at the first configure (needs network)
into `build/debug/_deps/`. Its headers are system headers: no warnings, no clang-tidy.

`tests/test_<module>.cpp` contains one test file per module, all compiled into one executable `tn_tests`, run with
`ctest --preset debug`. `main()` comes from doctest (`doctest::doctest_with_main`).

## Coding style

### C++

The rules follow the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/), C++23.

Other rules are stated and enforced by: `.clang-format` and `.clang-tidy`.

Checked in review: each file opens with a `//` comment saying what it is for; every public declaration
has a `/** @brief ... */` comment, with one `@param` per parameter and `@return`, `@warning`, `@note`
or `@pre` where they add information; comments inside functions explain why, not what.

### Python

The rules follow PEP 8, enforced by `ruff check` and `ruff format`.

### CMake

Lower-case commands, tabs.
Project variables `TN_UPPER_CASE`, internal helpers `_tn_lower_case`.
A comment above each target says what it is for.
