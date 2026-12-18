# Downstream native views: link the shared library at splendor_game.NATIVE_PREFIX.
from libcpp.string cimport string
from libcpp.vector cimport vector
from libcpp.optional cimport optional
from libc.stdint cimport uint8_t, uint16_t, uint32_t, uint64_t, int64_t

cdef extern from "splendor/state.hpp" namespace "splendor":
    cppclass ValidationResult:
        bint valid
        string message

cdef extern from "splendor/clock.hpp" namespace "splendor":
    cdef enum class TimeoutRule:
        Eliminate
        Flag
    cppclass NativeTimeControl "splendor::TimeControl":
        NativeTimeControl() except +
        uint64_t initial_ms
        uint64_t increment_ms
        TimeoutRule timeout
    ValidationResult validate_time_control(const NativeTimeControl&) except +
    cppclass GameClock:
        GameClock(const NativeTimeControl&, uint8_t) except +
        const NativeTimeControl& control()
        bint running()
        optional[uint8_t] actor()
        int64_t used_ms(double)
        int64_t limit_ms() except +
        bint expired(double)
        bint lost_on_time(double)
        int64_t remaining_ms(uint8_t, double) except +
        uint32_t own_turns() except +

cdef extern from "splendor/catalog.hpp" namespace "splendor":
    cppclass NativeCatalog "splendor::Catalog":
        const string& contract()
        const string& payload_sha256()

cdef extern from "splendor/turn.hpp" namespace "splendor":
    cppclass NativeDecision "splendor::Decision":
        pass
    cppclass NativeTurnChoice "splendor::TurnChoice":
        pass

cdef extern from "splendor/observation.hpp" namespace "splendor":
    cppclass NativeObservation "splendor::Observation":
        NativeDecision decision
        optional[uint8_t] observer
        uint32_t max_game_plies
        bint operator==(const NativeObservation&)

cdef extern from "splendor/episode.hpp" namespace "splendor":
    cppclass NativeTurnEpisode "splendor::TurnEpisode":
        NativeTurnEpisode(const NativeCatalog&, uint8_t, uint32_t, uint64_t, uint64_t) except +
        uint32_t max_game_plies()
        uint8_t player_count()
        const NativeDecision& world()
        const vector[NativeTurnChoice]& legal_choices()
        uint32_t game_ply()
        uint8_t current_player()
        uint64_t decision_seed() except +
        bint is_terminal()
        void select(size_t) except +
        size_t decided()
        NativeDecision decided_world(size_t) except +

cdef class Catalog:
    cdef NativeCatalog* _catalog

# Fischer time; native_time_control gives downstream clocks its native value.
cdef class TimeControl:
    cdef readonly uint64_t initial_ms
    cdef readonly uint64_t increment_ms
    cdef readonly str timeout
    cdef tuple _fields(self)

cdef NativeTimeControl native_time_control(TimeControl control)

# Borrowed agent views are read-only; _owner keeps native objects alive.
cdef class Episode:
    cdef NativeTurnEpisode* _episode
    cdef readonly Catalog catalog
    cdef object _owner

# Read-only views of a host's clock.
cdef class Clock:
    cdef const GameClock* _clock
    cdef object _owner

# An observation keeps its catalog alive.
cdef class Observation:
    cdef NativeObservation _observation
    cdef readonly Catalog catalog

cdef Episode episode_view(const NativeTurnEpisode* episode, Catalog catalog, object owner)
cdef Clock clock_view(const GameClock* clock, object owner)
