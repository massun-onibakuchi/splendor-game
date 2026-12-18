# splendor-game

Native Splendor for two to four players and agents of any kind: a C++20 game engine with staged
decisions, legal-choice surfaces, chance, seat and public views and replay; the referee of a
timed game with Fischer clocks, eliminations, placements and records; the observation and record
encodings a referee and its remote participants share; Python bindings; and a practical-play host
for matches of humans and agents.

Contracts live in [docs/specs](docs/specs/spec.md).

## Build and test

```sh
export CMAKE_BUILD_PARALLEL_LEVEL=4   # build jobs: native builds by cmake and by uv sync
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure   # includes the module_boundaries check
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

`splendor/referee.hpp` is the refereed game an arena or host drives, with its records;
`splendor/observation.hpp` is what a referee sends during play; `splendor/turn.hpp`,
`splendor/choice_columns.hpp` and `splendor/detail/*.hpp` are the surfaces and trusted fast
paths batched producers and searches build on.

Any catalog of the standard shape loads; its identity is its declared contract and payload
digest. Every seed derives from the seed law, whose domain-separation tag is the build
constant `SPLENDOR_GAME_SEED_NAMESPACE` (default `splendor-seed-derivation-v1`; the Python
build reads the same environment variable). Keep the default unless you must reproduce seeds
published under another tag.

## Python

```python
import time

from splendor_game import Catalog, Observation, Referee, TimeControl, derive64

def now_ms():
    return time.monotonic() * 1000

catalog = Catalog.standard()
referee = Referee(catalog, 2, 160, derive64(1, "setup"), derive64(1, "episode"),
                  TimeControl(300_000, 10_000))  # Fischer: 300 s, plus 10 s per turn
referee.run(now_ms())
while not referee.finished():
    seat = referee.episode.current_player()
    sent = referee.episode.observation(seat).to_bytes()  # what the referee sends the seat
    observation = Observation.from_bytes(catalog, sent)  # what the participant decodes
    referee.submit(seat, referee.decision(), observation.choices()[0], now_ms())
print(referee.result().placements, referee.record())
```

`submit` returns `None` or why it refused the key; `adjudicate`, `forfeit` and `end` let an
arena apply its own policy for eliminated seats. `choice_table()` and `action_space()` give
typed columns per legal choice; observation bytes batch into arrays with
`numpy.frombuffer(rows, numpy.dtype(OBSERVATION_DTYPE))`. `Referee.restore(catalog, record)`
replays a game: its `episode` gives every `decided_observation` and the final position.
`Episode` plays untimed games from seeds, for self-play.

Native extensions `cimport splendor_game.engine` and link the shared library under
`splendor_game.NATIVE_PREFIX`. `splendor_play` serves a match of humans and agents locally:
`make_server(setup, agents, static=..., catalog_path=..., archive=Archive(...), ...)`.
