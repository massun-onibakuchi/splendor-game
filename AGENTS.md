# AGENTS.md

Native Splendor engine and practical-play host (`include/`, `src/`, C++20), its Cython
binding and SDK for arena referees and participants (`python/splendor_game`), and the
host's Python driver (`python/splendor_play`).

## Environment

- C++: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`, then
  `ctest --test-dir build --output-on-failure`. `CMAKE_BUILD_PARALLEL_LEVEL` sets the build
  jobs of these builds and of the ones `uv sync` runs.
- Python through `uv`: `uv sync`, `uv run pytest`. `uv sync --reinstall-package
  splendor-game` rebuilds the native library after C++ changes.

## Design stance

- **Independent.** Nothing here imports, links or names model, search, feature, training
  or experiment code. Consumers build on the engine.
- **One engine for referee and participants.** Knowledge crosses a process boundary only
  as the versioned observation and record encodings, which decode, validated, to the same
  engine values. Hosts and arenas compose the engine and add no rules.
- **One referee, policy-free.** `Referee` alone keeps time, eliminations, results and
  records; hosts compose it. What an elimination means for further play (an automatic
  player, ending the game) is the caller's policy, never the engine's. `ctest` checks
  module boundaries (`cmake/check_boundaries.cmake`).
- **Trusted fast paths** stay in `splendor/detail/` and trust only engine-produced inputs.
- **Fast paths stay native.** No Python object per choice or per state on any bulk path;
  expose buffers. Measure engine changes with `benchmarks/playout_benchmark.cpp`; a
  checksum change means play changed.
- **Design for 2–4 players.** Two to four seats are supported; rules, state, views and
  surfaces never assume two.

## Docs

[`docs/specs/`](docs/specs/spec.md) holds the normative contracts, one per subsystem.
