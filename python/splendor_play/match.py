"""Driver for native matches, agent threads and persistence."""

from __future__ import annotations

import json
import threading
import time
from collections.abc import Iterator, Mapping
from contextlib import contextmanager
from typing import TYPE_CHECKING, Any

from splendor_game import Catalog
from splendor_play._native import MATCH_LOG_SCHEMA, HostMatch
from splendor_play.agents import Agent, AgentFactory, Job, MatchSetup, Thought

if TYPE_CHECKING:
    from splendor_play.archive import Archive


def _now() -> float:
    """Monotonic milliseconds."""
    return time.monotonic() * 1000.0


def games_json(setup: MatchSetup) -> dict[str, dict[str, Any]]:
    """Rules keyed by seat count."""
    return {
        str(count): {"max_game_plies": rules.max_game_plies, "conditions": dict(rules.conditions)}
        for count, rules in setup.games.items()
    }


def host_json(setup: MatchSetup) -> str:
    """Encode native host setup."""
    return json.dumps({
        "log_contract": setup.log_contract,
        "games": games_json(setup),
        "actors": [
            {"name": actor.label, "identity": actor.identity, "summary": actor.summary(),
             "player_counts": list(actor.player_counts)}
            for actor in setup.actors
        ],
    })


class Match:
    """Serialize native access. Jobs join predecessors outside the lock; only the current job can publish."""

    def __init__(
        self, native: HostMatch, setup: MatchSetup, agents: AgentFactory, archive: Archive | None
    ) -> None:
        self._native = native
        self._lock = threading.RLock()
        self._archive = archive
        offered = {actor.identity: actor for actor in setup.actors}
        seats = native.seats()
        self._setup = setup
        self._factory = agents
        self._seat_count = len(seats)
        self._agents: dict[int, Agent] = {
            seat: agents(offered[identity], seat, len(seats))
            for seat, (kind, identity) in enumerate(seats)
            if kind == "agent"
        }
        # One analyst per seat, since a grade reads that seat's view.
        self._analyst: str | None = None
        self._analysts: dict[int, Agent] = {}
        # Warm agents before clocks start.
        episode = native.episode()
        if not episode.is_terminal():
            for agent in self._agents.values():
                agent.warm(episode)
        self._job: Job | None = None
        self._last_thread: threading.Thread | None = None
        with self._lock:
            self._sync()

    @classmethod
    def create(
        cls, setup: MatchSetup, request: Mapping[str, Any], *, catalog: Catalog,
        agents: AgentFactory, archive: Archive | None,
    ) -> Match:
        native = HostMatch.create(catalog, host_json(setup), json.dumps(request), round(time.time() * 1000))
        return cls(native, setup, agents, archive)

    @classmethod
    def restore(
        cls, setup: MatchSetup, log: str, *, catalog: Catalog, agents: AgentFactory,
        archive: Archive | None,
    ) -> Match:
        """Replay the record into paused or finished state, with its clock; not search trees."""
        return cls(HostMatch.restore(catalog, host_json(setup), log), setup, agents, archive)

    @property
    def default_perspective(self) -> int:
        return self._native.default_perspective

    @property
    def game_id(self) -> str:
        return self._native.game_id

    # Commands

    @contextmanager
    def _transition(self) -> Iterator[None]:
        # Rejection can still adjudicate expiry.
        with self._lock:
            try:
                yield
            finally:
                self._sync()

    def start(self) -> None:
        with self._transition():
            self._native.start(_now())

    def pause(self) -> None:
        with self._transition():
            self._native.pause(_now())

    def resume(self) -> None:
        with self._transition():
            self._native.resume(_now())

    def close(self) -> None:
        """Stop and join the current job."""
        try:
            with self._transition():
                thread = self._last_thread
                self._native.close(_now())
        finally:
            # Join outside the lock, even on write failure.
            if thread is not None:
                thread.join()

    def play(self, action_key: str, revision: int) -> None:
        """Commit the acting human's choice."""
        with self._transition():
            self._native.play(action_key, revision, _now())

    def analyze(self, position: Any) -> None:
        """Review a finished position; None stops analysis."""
        with self._transition():
            self._native.analyze(position)

    def grade(self, actor: str | None) -> None:
        """Grade every past decision with an offered actor; None stops."""
        if actor is not None and actor != self._analyst:
            found = next((entry for entry in self._setup.actors if entry.label == actor), None)
            if found is None or self._seat_count not in found.player_counts:
                raise ValueError(f"no analyst {actor} for {self._seat_count} players")
            # Opening a model is slow: keep it outside the lock that state reads take.
            analysts = {seat: self._factory(found, seat, self._seat_count) for seat in range(self._seat_count)}
            with self._lock:
                self._analyst, self._analysts = actor, analysts
        with self._transition():
            self._native.grade(actor)

    # Views

    def state(self, perspective: int, since: int | None) -> bytes:
        """Seat JSON; adjudicates expired turns."""
        with self._transition():
            return self._native.state(perspective, since, _now())

    def grades(self, perspective: int, since: int) -> bytes:
        """Seat-projected grades from `since` on."""
        with self._lock:
            return self._native.grades(perspective, since)

    def export(self, perspective: int) -> str:
        """Seat-projected log with analysis redacted as required."""
        with self._lock:
            return self._native.export_log(perspective, _now())

    def export_text(self, perspective: int) -> str:
        with self._lock:
            return self._native.export_text(perspective, _now())

    # Jobs

    def _sync(self) -> None:
        """Sync the native job schedule and archive."""
        due = self._native.job()
        running = self._job
        if running is not None and (due is None or due.id != running.id):
            running.end()
            self._job = None
        if due is not None and self._job is None:
            self._launch(due)
        if self._archive is not None and self._native.unsaved():
            self._archive.save(self._native.game_id, self._native.archive_log(_now()))
            self._native.take_unsaved()

    def _launch(self, due: Any) -> None:
        job = Job(due.id, due.kind, due.seat, due.root_actor, due.position, due.played or None)
        agents = self._analysts if due.kind == "grade" else self._agents
        # Draining a predecessor charges the new move.
        try:
            thought = agents[due.seat].start(
                job, self._native.job_episode(), self._native.clock(), _now())
            thread = threading.Thread(target=self._run, args=(job, thought, self._last_thread), daemon=True)
            thread.start()
        except Exception as error:
            job.end()
            self._native.fail(job.id, str(error), _now())
            return
        self._job = job
        self._last_thread = thread

    def _run(self, job: Job, thought: Thought, previous: threading.Thread | None) -> None:
        try:
            # Native players are not reentrant.
            if previous is not None:
                previous.join()
            move = thought.run(lambda report, count: self._publish(job, report, count))
        except Exception as error:
            with self._transition():
                if self._job is job:
                    self._job = None
                    self._native.fail(job.id, str(error), _now())
            return

        # Agent failures pause; write failures leave persistence pending.
        with self._transition():
            if self._job is not job:
                return
            self._job = None
            try:
                if job.kind != "move":
                    self._native.finish(job.id, _now())
                elif move is None:
                    raise ValueError("a move job ended without a selection")
                else:
                    self._native.play_agent(job.id, move.choice, move.report, _now())
            except Exception as error:
                self._native.fail(job.id, str(error), _now())

    def _publish(self, job: Job, report: str, work: int) -> None:
        with self._lock:
            self._native.publish(job.id, report, work)


__all__ = ["MATCH_LOG_SCHEMA", "Match", "games_json", "host_json"]
