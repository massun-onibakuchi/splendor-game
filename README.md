# splendor-game

Native Splendor for two to four players and agents of any kind: a C++20 game engine with staged
decisions, legal-choice surfaces, chance, seat and public views, replay and match clocks; the
observation and record encodings an arena referee and its remote participants share; Python
bindings; and a practical-play host for matches of humans and agents.

Contracts live in [docs/specs](docs/specs/spec.md).

## Build and test

```sh
export CMAKE_BUILD_PARALLEL_LEVEL=4   # build jobs: native builds by cmake and by uv sync
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/splendor_game_benchmark 3000      # uniform playouts: staged, recorded

uv sync
uv run pytest
```

## C++

Add this directory, or install it and use the CMake package:

```cmake
add_subdirectory(splendor-game)            # SPLENDOR_GAME_CATALOG names the catalog
# or
find_package(SplendorGame CONFIG REQUIRED) # SplendorGame_CATALOG names the catalog
target_link_libraries(your_target PRIVATE splendor::game)
```

`splendor/episode.hpp` is the recorded game a host drives; `splendor/observation.hpp` and
`splendor/record.hpp` are what crosses a process boundary; `splendor/turn.hpp`,
`splendor/choice_columns.hpp` and `splendor/detail/*.hpp` are the surfaces and trusted
fast paths batched producers and searches build on.

Any catalog of the standard shape loads; its identity is its declared contract and payload
digest. Every seed derives from the seed law, whose domain-separation tag is the build
constant `SPLENDOR_GAME_SEED_NAMESPACE` (default `splendor-seed-derivation-v1`; the Python
build reads the same environment variable). Keep the default unless you must reproduce seeds
published under another tag.

## Python

```python
from splendor_game import Catalog, Episode, Observation, derive64

catalog = Catalog.standard()
episode = Episode(catalog, 2, 160, derive64(1, "setup"), derive64(1, "episode"))
while not episode.is_terminal():
    observation = episode.observation(episode.current_player())  # what a referee sends
    episode.select(observation.choices()[0])                    # a key, as submitted
print(episode.result().placements, episode.record())

# Online, the same objects decode from what the referee sends.
observation = Observation.from_bytes(catalog, payload)  # or Observation.from_json(catalog, text)
```

`choice_table()` and `action_space()` give typed columns per legal choice; observation bytes
batch into arrays with `numpy.frombuffer(rows, numpy.dtype(OBSERVATION_DTYPE))`.
`replay_record(catalog, record)` replays a game to any `decided_observation`.

Native extensions `cimport splendor_game.engine` and link the shared library under
`splendor_game.NATIVE_PREFIX`. `splendor_play` serves a match of humans and agents locally:
`make_server(setup, agents, static=..., catalog_path=..., archive=Archive(...), ...)`.
