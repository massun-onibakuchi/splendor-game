"""Agent protocol for the play host."""
from __future__ import annotations

import threading
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass
from typing import Any, Protocol

from splendor_game import Clock, Episode

Publish = Callable[[str, int], None]


class PlayerRef(Protocol):
    """Stable identity groups archives across names and paths."""

    label: str
    identity: str
    player_counts: Sequence[int]

    def summary(self) -> dict[str, Any]: ...


class GameRules(Protocol):
    """Rules by seat count; conditions are logged verbatim."""

    max_game_plies: int
    conditions: Mapping[str, Any]


class MatchSetup(Protocol):
    """Offered actors, rules by seat count and persisted log contract."""

    log_contract: str
    games: Mapping[int, GameRules]
    actors: Sequence[PlayerRef]


class Job:
    """
    root_actor may differ from the search seat. `played` is the action key a grade judges.
    on_end runs when the job ends.
    """

    def __init__(self, id: int, kind: str, seat: int, root_actor: int,
                 position: int | None = None, played: str | None = None) -> None:
        self.id = id
        self.kind = kind
        self.seat = seat
        self.root_actor = root_actor
        self.position = position
        self.played = played
        self._ended = threading.Event()
        self._lock = threading.Lock()
        self._on_end: list[Callable[[], None]] = []

    @property
    def ended(self) -> bool:
        return self._ended.is_set()

    def on_end(self, callback: Callable[[], None]) -> None:
        with self._lock:
            if not self._ended.is_set():
                self._on_end.append(callback)
                return
        callback()

    def end(self) -> None:
        with self._lock:
            self._ended.set()
            callbacks, self._on_end = self._on_end, []
        for callback in callbacks:
            callback()


@dataclass(frozen=True)
class Move:
    """Choice is a legal-choice index."""

    choice: int
    report: str | None = None


class Thought(Protocol):
    """Runs outside the host lock; only move jobs return a selection."""

    def run(self, publish: Publish) -> Move | None: ...


class Agent(Protocol):
    """One agent per seat; warm before clocks and receive read-only native views."""

    def warm(self, episode: Episode) -> None: ...
    def start(self, job: Job, episode: Episode, clock: Clock, now_ms: float) -> Thought: ...


# Factory arguments: actor, seat, seat count.
AgentFactory = Callable[[PlayerRef, int, int], Agent]

__all__ = [
    "Agent", "AgentFactory", "GameRules", "Job", "MatchSetup", "Move", "PlayerRef", "Publish",
    "Thought",
]
