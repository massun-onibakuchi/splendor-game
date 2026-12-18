# distutils: language = c++
"""Native game, observation and clock bindings."""
from libcpp.string cimport string
from libcpp.vector cimport vector
from libcpp.optional cimport optional
from libc.stdint cimport int8_t, uint8_t, uint16_t, uint32_t, uint64_t
from libc.string cimport memcpy
from cpython.bytes cimport PyBytes_AS_STRING, PyBytes_FromStringAndSize

from pathlib import Path

cdef extern from *:
    """
    #include "splendor/action_tree.hpp"
    #include "splendor/action_space.hpp"
    #include "splendor/primary.hpp"
    #include "splendor/contracts.hpp"
    #include "splendor/catalog.hpp"
    #include "splendor/observation.hpp"
    #include "splendor/record.hpp"
    #include "splendor/seed.hpp"
    #include "splendor/turn.hpp"
    static splendor::Catalog* splendor_load_catalog(const std::string& path) {
        return new splendor::Catalog(splendor::Catalog::load(path));
    }
    static splendor::Catalog* splendor_parse_catalog(const std::string& text) {
        return new splendor::Catalog(splendor::Catalog::parse(text));
    }
    static std::string splendor_game_contract(std::uint8_t players) {
        return std::string(splendor::game_contract(players));
    }
    static std::string splendor_catalog_contract() { return std::string(splendor::kCatalogContract); }
    static std::string splendor_staged_contract() { return std::string(splendor::kStagedActionContract); }
    static std::string splendor_seed_contract() { return std::string(splendor::kSeedContract); }
    static std::string splendor_observation_contract() { return std::string(splendor::kObservationContract); }
    static std::string splendor_record_contract() { return std::string(splendor::kGameRecordContract); }
    static std::string splendor_catalog_sha256() { return std::string(splendor::kCatalogPayloadSha256); }
    static std::uint64_t splendor_derive64(std::uint64_t root, const std::string& domain,
                                           const std::vector<std::uint64_t>& coordinates) {
        return splendor::derive64(root, domain, coordinates);
    }
    static std::vector<std::string> splendor_phase_names() {
        return {std::string(splendor::decision_phase_name(splendor::DecisionPhase::Main)),
                std::string(splendor::decision_phase_name(splendor::DecisionPhase::Cleanup))};
    }
    static std::vector<std::string> splendor_action_family_names() {
        std::vector<std::string> names;
        for (std::size_t code = 0; code < splendor::kActionFamilyCount; ++code) {
            names.emplace_back(splendor::action_family_name(static_cast<splendor::ActionFamily>(code)));
        }
        return names;
    }
    static std::vector<std::string> splendor_action_kind_names() {
        std::vector<std::string> names;
        for (int code = 0; code <= static_cast<int>(splendor::ActionKind::EndTurn); ++code) {
            names.emplace_back(splendor::action_kind_name(static_cast<splendor::ActionKind>(code)));
        }
        return names;
    }
    static std::vector<std::string> splendor_primary_family_names() {
        std::vector<std::string> names;
        for (int code = 0; code <= static_cast<int>(splendor::PrimaryFamily::PassForced); ++code) {
            names.emplace_back(splendor::primary_family_name(static_cast<splendor::PrimaryFamily>(code)));
        }
        return names;
    }
    struct SplendorField {
        std::string name;
        std::size_t offset{};
        std::size_t width{};
        std::vector<std::size_t> shape;
    };
    static std::vector<SplendorField> splendor_observation_fields() {
        std::vector<SplendorField> fields;
        for (const splendor::ObservationField& field : splendor::kObservationFields) {
            fields.push_back({std::string(field.name), field.offset, field.width,
                              {field.shape.begin(), field.shape.begin() + field.rank}});
        }
        return fields;
    }
    """
    NativeCatalog* splendor_load_catalog(const string&) except +
    NativeCatalog* splendor_parse_catalog(const string&) except +
    string splendor_game_contract(uint8_t) except +
    string splendor_catalog_contract()
    string splendor_staged_contract()
    string splendor_seed_contract()
    string splendor_observation_contract()
    string splendor_record_contract()
    string splendor_catalog_sha256()
    uint64_t splendor_derive64(uint64_t, const string&, const vector[uint64_t]&) except +
    vector[string] splendor_phase_names() except +
    vector[string] splendor_action_family_names() except +
    vector[string] splendor_action_kind_names() except +
    vector[string] splendor_primary_family_names() except +
    cppclass SplendorField:
        string name
        size_t offset
        size_t width
        vector[size_t] shape
    vector[SplendorField] splendor_observation_fields() except +

cdef extern from "splendor/choice_columns.hpp" namespace "splendor":
    cppclass ChoiceColumns:
        size_t rows
        vector[uint8_t] phase
        vector[uint8_t] family
        vector[uint16_t] intent
        vector[uint8_t] null_take
        vector[uint8_t] primary
        vector[int8_t] token_delta
        vector[uint8_t] payment
        vector[uint8_t] tier
        vector[uint8_t] market_slot
        vector[uint8_t] reserve_slot
        vector[uint16_t] card
        vector[uint8_t] eligible_nobles
        vector[uint8_t] returned
        vector[uint8_t] noble_slot
    const uint8_t kNoChoiceField
    const uint16_t kNoChoiceCard
    const size_t kTokenColorCount

cdef extern from "splendor/action_space.hpp" namespace "splendor":
    cdef enum class ActionKind:
        pass
    cppclass ActionSpace:
        vector[ActionKind] kind
        vector[uint16_t] parent
        vector[uint16_t] choice
        vector[uint8_t] tokens
        vector[uint16_t] card
        vector[uint8_t] tier
        vector[uint8_t] noble_slot
    const uint16_t kNoAction

cdef extern from "splendor/contracts.hpp" namespace "splendor":
    const uint8_t kMinPlayers
    const uint8_t kMaxPlayers

cdef extern from "splendor/observation.hpp" namespace "splendor":
    const size_t kObservationBytes

cdef extern from *:
    """
    #include "splendor/episode.hpp"
    #include "splendor/choice_columns.hpp"
    #include "splendor/detail/turn.hpp"
    #include <span>
    static void splendor_choice_columns(const std::vector<splendor::TurnChoice>& choices,
                                        splendor::ChoiceColumns& out) {
        splendor::write_choice_columns(choices, out);
    }
    static void splendor_action_space(const std::vector<splendor::TurnChoice>& choices,
                                      splendor::ActionSpace& out) {
        splendor::write_action_space(choices, out);
    }
    static std::vector<std::string> splendor_choice_keys(const std::vector<splendor::TurnChoice>& choices) {
        std::vector<std::string> keys;
        keys.reserve(choices.size());
        for (const splendor::TurnChoice& choice : choices) keys.push_back(splendor::choice_key(choice));
        return keys;
    }
    static std::string splendor_phase(const splendor::TurnEpisode& episode) {
        if (episode.is_terminal()) return "terminal";
        return std::string(splendor::decision_phase_name(episode.world().phase));
    }
    static void splendor_select_key(splendor::TurnEpisode& episode, const std::string& key) {
        episode.select(std::string_view(key));
    }
    static std::string splendor_decided_key(const splendor::TurnEpisode& episode, std::size_t index) {
        if (index >= episode.decided()) throw std::out_of_range("decided index is out of range");
        return splendor::choice_key(episode.decided_choice(index));
    }
    static splendor::Observation splendor_observe(
        const splendor::Decision& world, std::optional<std::uint8_t> observer, std::uint32_t max_game_plies) {
        return observer ? splendor::seat_observation(world, *observer, max_game_plies)
                        : splendor::public_observation(world, max_game_plies);
    }
    static splendor::Observation splendor_episode_observation(
        const splendor::TurnEpisode& episode, std::optional<std::uint8_t> observer) {
        if (episode.is_terminal()) throw std::invalid_argument("a finished episode has no decision");
        return splendor_observe(episode.world(), observer, episode.max_game_plies());
    }
    static splendor::Observation splendor_decided_observation(
        const splendor::TurnEpisode& episode, std::size_t index, std::optional<std::uint8_t> observer) {
        return splendor_observe(episode.decided_world(index), observer, episode.max_game_plies());
    }
    static void splendor_encode_observation(const splendor::Observation& observation, unsigned char* out) {
        splendor::encode_observation(
            observation, std::span<std::uint8_t, splendor::kObservationBytes>(out, splendor::kObservationBytes));
    }
    static splendor::Observation splendor_decode_observation(
        const unsigned char* data, std::size_t size, const splendor::Catalog& catalog) {
        return splendor::decode_observation(std::span<const std::uint8_t>(data, size), catalog);
    }
    static std::string splendor_observation_json(const splendor::Observation& observation) {
        return splendor::observation_json(observation).dump();
    }
    static splendor::Observation splendor_parse_observation(const std::string& text, const splendor::Catalog& catalog) {
        return splendor::parse_observation(splendor::Json::parse(text), catalog);
    }
    static std::vector<splendor::TurnChoice> splendor_observation_choices(
        const splendor::Observation& observation, const splendor::Catalog& catalog) {
        if (observation.observer != observation.decision.state.current_player) {
            throw std::invalid_argument("only the acting seat's observation has legal choices");
        }
        std::vector<splendor::TurnChoice> choices;
        splendor::detail::legal_choices(observation.decision, catalog, choices);
        return choices;
    }
    static std::uint8_t splendor_observation_phase(const splendor::Observation& observation) {
        return static_cast<std::uint8_t>(observation.decision.phase);
    }
    static std::uint8_t splendor_observation_actor(const splendor::Observation& observation) {
        return observation.decision.state.current_player;
    }
    static std::uint8_t splendor_observation_players(const splendor::Observation& observation) {
        return observation.decision.state.player_count;
    }
    static std::uint32_t splendor_observation_ply(const splendor::Observation& observation) {
        return observation.decision.state.game_ply;
    }
    struct SplendorResult {
        std::string reason;
        std::vector<int> winners;
        std::vector<int> final_prestige;
        std::vector<int> purchased_cards;
        int timed_out_seat{-1};
        std::vector<double> utilities;
        std::vector<int> placements;
    };
    static SplendorResult splendor_result(const splendor::MatchResult& result) {
        SplendorResult out;
        out.reason = splendor::match_termination_name(result.reason);
        const auto utilities = splendor::match_utilities(result);
        const auto placements = splendor::match_placements(result);
        for (std::uint8_t seat = 0; seat < result.player_count; ++seat) {
            if (splendor::contains(result.winners, seat)) out.winners.push_back(seat);
            out.final_prestige.push_back(result.final_prestige[seat]);
            out.purchased_cards.push_back(result.purchased_cards[seat]);
            out.utilities.push_back(utilities[seat]);
            out.placements.push_back(placements[seat]);
        }
        if (result.timed_out_seat) out.timed_out_seat = *result.timed_out_seat;
        return out;
    }
    static SplendorResult splendor_episode_result(const splendor::TurnEpisode& episode) {
        if (!episode.terminal()) throw std::invalid_argument("an unfinished episode has no result");
        return splendor_result(splendor::match_result(*episode.terminal()));
    }
    static std::optional<SplendorResult> splendor_episode_timeout(
        const splendor::TurnEpisode& episode, const splendor::GameClock& clock, double now_ms) {
        const std::optional<splendor::MatchResult> timeout = episode.adjudicate_timeout(clock, now_ms);
        if (!timeout) return std::nullopt;
        return splendor_result(*timeout);
    }
    static std::string splendor_game_record(const splendor::TurnEpisode& episode, bool timed_out) {
        return splendor::game_record(episode, timed_out).dump();
    }
    struct SplendorReplay {
        splendor::TurnEpisode* episode{};
        std::optional<SplendorResult> result;
    };
    static SplendorReplay splendor_replay_record(const std::string& text, const splendor::Catalog& catalog) {
        splendor::ReplayedRecord replayed = splendor::replay_record(splendor::Json::parse(text), catalog);
        SplendorReplay out;
        if (replayed.result) out.result = splendor_result(*replayed.result);
        out.episode = replayed.episode.release();
        return out;
    }
    """
    void splendor_choice_columns(const vector[NativeTurnChoice]&, ChoiceColumns&) except +
    void splendor_action_space(const vector[NativeTurnChoice]&, ActionSpace&) except +
    vector[string] splendor_choice_keys(const vector[NativeTurnChoice]&) except +
    string splendor_phase(const NativeTurnEpisode&) except +
    void splendor_select_key(NativeTurnEpisode&, const string&) except +
    string splendor_decided_key(const NativeTurnEpisode&, size_t) except +
    NativeObservation splendor_episode_observation(const NativeTurnEpisode&, optional[uint8_t]) except +
    NativeObservation splendor_decided_observation(const NativeTurnEpisode&, size_t, optional[uint8_t]) except +
    void splendor_encode_observation(const NativeObservation&, unsigned char*)
    NativeObservation splendor_decode_observation(const unsigned char*, size_t, const NativeCatalog&) except +
    string splendor_observation_json(const NativeObservation&) except +
    NativeObservation splendor_parse_observation(const string&, const NativeCatalog&) except +
    vector[NativeTurnChoice] splendor_observation_choices(const NativeObservation&, const NativeCatalog&) except +
    uint8_t splendor_observation_phase(const NativeObservation&)
    uint8_t splendor_observation_actor(const NativeObservation&)
    uint8_t splendor_observation_players(const NativeObservation&)
    uint32_t splendor_observation_ply(const NativeObservation&)
    cppclass SplendorResult:
        string reason
        vector[int] winners
        vector[int] final_prestige
        vector[int] purchased_cards
        int timed_out_seat
        vector[double] utilities
        vector[int] placements
    SplendorResult splendor_episode_result(const NativeTurnEpisode&) except +
    optional[SplendorResult] splendor_episode_timeout(const NativeTurnEpisode&, const GameClock&, double) except +
    string splendor_game_record(const NativeTurnEpisode&, bint) except +
    cppclass SplendorReplay:
        NativeTurnEpisode* episode
        optional[SplendorResult] result
    SplendorReplay splendor_replay_record(const string&, const NativeCatalog&) except +

MIN_PLAYERS = kMinPlayers
MAX_PLAYERS = kMaxPlayers
GAME_CONTRACTS = {
    players: splendor_game_contract(players).decode("ascii")
    for players in range(MIN_PLAYERS, MAX_PLAYERS + 1)
}
CATALOG_CONTRACT = splendor_catalog_contract().decode("ascii")
STAGED_ACTION_CONTRACT = splendor_staged_contract().decode("ascii")
SEED_CONTRACT = splendor_seed_contract().decode("ascii")
OBSERVATION_CONTRACT = splendor_observation_contract().decode("ascii")
GAME_RECORD_CONTRACT = splendor_record_contract().decode("ascii")
CATALOG_SHA256 = splendor_catalog_sha256().decode("ascii")

# Installed CMake package prefix.
NATIVE_PREFIX = Path(__file__).resolve().parent / "_core"
STANDARD_CATALOG = NATIVE_PREFIX / "share/splendor-game/standard-catalog-v1/catalog.json"

# Enum names indexed by column code.
PHASES = tuple(name.decode("ascii") for name in splendor_phase_names())
ACTION_FAMILIES = tuple(name.decode("ascii") for name in splendor_action_family_names())
PRIMARY_FAMILIES = tuple(name.decode("ascii") for name in splendor_primary_family_names())
ACTION_KINDS = tuple(name.decode("ascii") for name in splendor_action_kind_names())
NO_ACTION = kNoAction
NO_FIELD = kNoChoiceField
NO_CARD = kNoChoiceCard

OBSERVATION_BYTES = kObservationBytes


def _observation_dtype():
    names, formats, offsets = [], [], []
    for field in splendor_observation_fields():
        scalar = {1: "u1", 2: "<u2", 4: "<u4"}[field.width]
        shape = tuple(field.shape)
        names.append(field.name.decode("ascii"))
        formats.append(f"{shape}{scalar}".replace(" ", "") if shape else scalar)
        offsets.append(field.offset)
    return {"names": names, "formats": formats, "offsets": offsets, "itemsize": kObservationBytes}


# Observation bytes as a numpy structured dtype: numpy.dtype(OBSERVATION_DTYPE) views a batch
# of encodings without copying.
OBSERVATION_DTYPE = _observation_dtype()


def derive64(root, str domain, coordinates=()):
    """Derive a uint64 seed from root, domain and coordinates."""
    cdef uint64_t seed = root
    cdef vector[uint64_t] native
    for coordinate in coordinates:
        native.push_back(coordinate)
    return splendor_derive64(seed, domain.encode("utf-8"), native)


cdef TimeControl time_control(str kind, allowance_ms, forfeit_on_timeout=()) except *:
    cdef TimeControl control
    if kind == "turn":
        control.kind = ClockKind.Turn
    elif kind == "bank":
        control.kind = ClockKind.Bank
    else:
        raise ValueError("time control kind must be turn or bank")
    for milliseconds in allowance_ms:
        control.allowance_ms.push_back(milliseconds)
    for forfeit in forfeit_on_timeout:
        control.forfeit_on_timeout.push_back(forfeit)
    cdef ValidationResult result = validate_time_control(control)
    if not result.valid:
        raise ValueError(result.message.decode("utf-8"))
    return control


cdef object _column(const void* data, size_t count, str fmt, size_t itemsize, tuple shape):
    """Copy a column into a shaped buffer."""
    cdef bytearray storage = bytearray(count * itemsize)
    if count:
        memcpy(<char*>storage, data, count * itemsize)
    return memoryview(storage).cast(fmt, shape)


cdef tuple _keys(const vector[NativeTurnChoice]& choices):
    return tuple(key.decode("ascii") for key in splendor_choice_keys(choices))


cdef dict _choice_table(const vector[NativeTurnChoice]& choices):
    cdef ChoiceColumns columns
    splendor_choice_columns(choices, columns)
    cdef size_t rows = columns.rows
    cdef tuple wide = (rows, kTokenColorCount)
    return {
        "phase": _column(columns.phase.data(), rows, "B", 1, (rows,)),
        "family": _column(columns.family.data(), rows, "B", 1, (rows,)),
        "intent": _column(columns.intent.data(), rows, "H", 2, (rows,)),
        "null_take": _column(columns.null_take.data(), rows, "B", 1, (rows,)),
        "primary": _column(columns.primary.data(), rows, "B", 1, (rows,)),
        "token_delta": _column(columns.token_delta.data(), rows * kTokenColorCount, "b", 1, wide),
        "payment": _column(columns.payment.data(), rows * kTokenColorCount, "B", 1, wide),
        "tier": _column(columns.tier.data(), rows, "B", 1, (rows,)),
        "market_slot": _column(columns.market_slot.data(), rows, "B", 1, (rows,)),
        "reserve_slot": _column(columns.reserve_slot.data(), rows, "B", 1, (rows,)),
        "card": _column(columns.card.data(), rows, "H", 2, (rows,)),
        "eligible_nobles": _column(columns.eligible_nobles.data(), rows, "B", 1, (rows,)),
        "returned": _column(columns.returned.data(), rows * kTokenColorCount, "B", 1, wide),
        "noble_slot": _column(columns.noble_slot.data(), rows, "B", 1, (rows,)),
    }


cdef dict _action_space(const vector[NativeTurnChoice]& choices):
    cdef ActionSpace space
    splendor_action_space(choices, space)
    cdef size_t rows = space.kind.size()
    return {
        "kind": _column(space.kind.data(), rows, "B", 1, (rows,)),
        "parent": _column(space.parent.data(), rows, "H", 2, (rows,)),
        "choice": _column(space.choice.data(), rows, "H", 2, (rows,)),
        "tokens": _column(space.tokens.data(), rows * kTokenColorCount, "B", 1, (rows, kTokenColorCount)),
        "card": _column(space.card.data(), rows, "H", 2, (rows,)),
        "tier": _column(space.tier.data(), rows, "B", 1, (rows,)),
        "noble_slot": _column(space.noble_slot.data(), rows, "B", 1, (rows,)),
    }


cdef optional[uint8_t] _observer(observer) except *:
    """A seat, or the public for None."""
    cdef optional[uint8_t] seat
    cdef uint8_t value
    if observer is not None:
        value = observer
        seat.emplace(value)
    return seat


cdef Observation _observation(NativeObservation native, Catalog catalog):
    cdef Observation observation = Observation.__new__(Observation)
    observation._observation = native
    observation.catalog = catalog
    return observation


cdef int _require_owned(Episode episode) except -1:
    if episode._owner is not None:
        raise ValueError("a view of a host's episode cannot change it")
    return 0


cdef class Catalog:
    """Immutable catalog; pin its payload_sha256."""

    def __init__(self, path):
        if self._catalog != NULL:
            raise ValueError("a catalog is constructed once")
        self._catalog = splendor_load_catalog(str(path).encode("utf-8"))

    def __dealloc__(self):
        del self._catalog

    @staticmethod
    def standard():
        """Shipped standard catalog."""
        return Catalog(STANDARD_CATALOG)

    @staticmethod
    def from_json(str text):
        """A catalog sent as JSON text, such as by a referee."""
        cdef Catalog catalog = Catalog.__new__(Catalog)
        catalog._catalog = splendor_parse_catalog(text.encode("utf-8"))
        return catalog

    @property
    def contract(self):
        """Declared contract name."""
        return self._catalog.contract().decode("ascii")

    @property
    def payload_sha256(self):
        """Canonical payload digest."""
        return self._catalog.payload_sha256().decode("ascii")


cdef class Result:
    """How a game ended. Seat tuples hold the seated seats; `placements` rank them for ratings."""
    cdef readonly str reason
    cdef readonly tuple winners
    cdef readonly tuple final_prestige
    cdef readonly tuple purchased_cards
    cdef readonly object timed_out_seat
    cdef readonly tuple utilities
    cdef readonly tuple placements

    def __eq__(self, other):
        if not isinstance(other, Result):
            return NotImplemented
        return self._fields() == (<Result>other)._fields()

    def __hash__(self):
        return hash(self._fields())

    def __repr__(self):
        return (f"Result(reason={self.reason!r}, winners={self.winners!r}, "
                f"final_prestige={self.final_prestige!r}, placements={self.placements!r})")

    cdef tuple _fields(self):
        return (self.reason, self.winners, self.final_prestige, self.purchased_cards,
                self.timed_out_seat, self.utilities, self.placements)


cdef Result _result(const SplendorResult& native):
    cdef Result result = Result.__new__(Result)
    result.reason = native.reason.decode("ascii")
    result.winners = tuple(native.winners)
    result.final_prestige = tuple(native.final_prestige)
    result.purchased_cards = tuple(native.purchased_cards)
    result.timed_out_seat = None if native.timed_out_seat < 0 else native.timed_out_seat
    result.utilities = tuple(native.utilities)
    result.placements = tuple(native.placements)
    return result


cdef class Observation:
    """A pending decision as a seat or the public (observer None) knows it: what a referee
    sends and a participant decodes (`splendor-observation-v1`). Decoding validates."""

    def __init__(self):
        raise TypeError("observations come from an Episode, from_bytes or from_json")

    @staticmethod
    def from_bytes(Catalog catalog not None, const unsigned char[::1] data not None):
        cdef size_t size = data.shape[0]
        return _observation(
            splendor_decode_observation(&data[0] if size else NULL, size, catalog._catalog[0]), catalog)

    @staticmethod
    def from_json(Catalog catalog not None, str text):
        return _observation(splendor_parse_observation(text.encode("utf-8"), catalog._catalog[0]), catalog)

    def to_bytes(self):
        """OBSERVATION_BYTES canonical bytes, laid out as OBSERVATION_DTYPE."""
        cdef bytes out = PyBytes_FromStringAndSize(NULL, kObservationBytes)
        splendor_encode_observation(self._observation, <unsigned char*>PyBytes_AS_STRING(out))
        return out

    def to_json(self):
        """The state's fields as the observer knows them, with observer, phase and cap."""
        return splendor_observation_json(self._observation).decode("utf-8")

    @property
    def observer(self):
        """The observing seat, or None for the public."""
        return self._observation.observer.value() if self._observation.observer.has_value() else None

    @property
    def phase(self):
        return PHASES[splendor_observation_phase(self._observation)]

    @property
    def player_count(self):
        return splendor_observation_players(self._observation)

    @property
    def current_player(self):
        return splendor_observation_actor(self._observation)

    @property
    def acting(self):
        """Whether the observer decides here, so the observation has legal choices."""
        return self.observer == self.current_player

    @property
    def game_ply(self):
        return splendor_observation_ply(self._observation)

    @property
    def max_game_plies(self):
        return self._observation.max_game_plies

    def choices(self):
        """The acting seat's legal keys, in the referee's choice order."""
        return _keys(splendor_observation_choices(self._observation, self.catalog._catalog[0]))

    def choice_table(self):
        """`Episode.choice_table` of the acting seat's decision."""
        return _choice_table(splendor_observation_choices(self._observation, self.catalog._catalog[0]))

    def action_space(self):
        """`Episode.action_space` of the acting seat's decision."""
        return _action_space(splendor_observation_choices(self._observation, self.catalog._catalog[0]))

    def __eq__(self, other):
        if not isinstance(other, Observation):
            return NotImplemented
        return self._observation == (<Observation>other)._observation

    def __hash__(self):
        return hash(self.to_bytes())


cdef class Episode:
    """Owns its catalog; resolves chance and forced choices natively."""

    def __init__(self, Catalog catalog not None, uint8_t player_count, uint32_t max_game_plies,
                 uint64_t setup_seed, uint64_t episode_seed):
        if self._episode != NULL:
            raise ValueError("an episode is constructed once")
        self.catalog = catalog
        self._episode = new NativeTurnEpisode(
            catalog._catalog[0], player_count, max_game_plies, setup_seed, episode_seed)

    def __dealloc__(self):
        if self._owner is None:
            del self._episode

    @property
    def max_game_plies(self):
        return self._episode.max_game_plies()

    @property
    def player_count(self):
        return self._episode.player_count()

    def phase(self):
        """`main`, `cleanup` or `terminal`."""
        return splendor_phase(self._episode[0]).decode("ascii")

    def game_ply(self):
        return self._episode.game_ply()

    def current_player(self):
        return self._episode.current_player()

    def decision_seed(self):
        """Acting seat's decision seed."""
        return self._episode.decision_seed()

    def choice_count(self):
        return self._episode.legal_choices().size()

    def choices(self):
        """Legal keys in choice order."""
        return _keys(self._episode.legal_choices())

    def choice_table(self):
        """Typed choice-order buffers; token vectors are (rows, 6), absent fields use NO_FIELD/NO_CARD. Raises at terminal."""
        if self._episode.is_terminal():
            raise ValueError("a finished episode has no decision")
        return _choice_table(self._episode.legal_choices())

    def action_space(self):
        """Follow parent from NO_ACTION; terminal rows select by choice index. Rows expire on selection. NO_CARD on a reserve means blind."""
        if self._episode.is_terminal():
            raise ValueError("a finished episode has no decision")
        return _action_space(self._episode.legal_choices())

    def observation(self, observer=None):
        """The pending decision as `observer`, a seat or None for the public, knows it."""
        return _observation(splendor_episode_observation(self._episode[0], _observer(observer)), self.catalog)

    def write_observation(self, unsigned char[::1] out not None, observer=None):
        """Encode `observation(observer)` into `out`, a writable OBSERVATION_BYTES row of a batch."""
        if out.shape[0] != kObservationBytes:
            raise ValueError(f"an observation row is {kObservationBytes} bytes")
        cdef NativeObservation observation = splendor_episode_observation(self._episode[0], _observer(observer))
        splendor_encode_observation(observation, &out[0])

    def decided(self):
        """Exposed decisions decided so far: the pending decision's number."""
        return self._episode.decided()

    def decided_key(self, size_t index):
        return splendor_decided_key(self._episode[0], index).decode("ascii")

    def decided_observation(self, size_t index, observer=None):
        """Decided decision `index` as `observer`, a seat or None for the public, knew it."""
        return _observation(
            splendor_decided_observation(self._episode[0], index, _observer(observer)), self.catalog)

    def is_terminal(self):
        return bool(self._episode.is_terminal())

    def result(self):
        """The finished game's Result."""
        return _result(splendor_episode_result(self._episode[0]))

    def adjudicate_timeout(self, Clock clock not None, double now_ms):
        """The pending actor's timeout Result under `clock`, or None."""
        cdef optional[SplendorResult] timeout = splendor_episode_timeout(self._episode[0], clock._clock[0], now_ms)
        return _result(timeout.value()) if timeout.has_value() else None

    def record(self, bint timed_out=False):
        """`splendor-game-record-v1` JSON that replays this game, with its result once decided;
        `timed_out` records the pending actor's loss on time."""
        return splendor_game_record(self._episode[0], timed_out).decode("utf-8")

    def select(self, str action_key):
        """Reject invalid keys without mutation."""
        _require_owned(self)
        splendor_select_key(self._episode[0], action_key.encode("ascii"))

    def select_index(self, size_t index):
        """Select by legal choice index."""
        _require_owned(self)
        self._episode.select(index)


def replay_record(Catalog catalog not None, str record):
    """A recorded game replayed and verified: its Episode at the recorded position, and its
    Result or None while undecided."""
    cdef SplendorReplay replayed = splendor_replay_record(record.encode("utf-8"), catalog._catalog[0])
    cdef Episode episode = Episode.__new__(Episode)
    episode.catalog = catalog
    episode._episode = replayed.episode
    return episode, (_result(replayed.result.value()) if replayed.result.has_value() else None)


cdef class Clock:
    """Turn or bank clock; one allowance per seat. Caller supplies monotonic milliseconds."""

    def __init__(self, str kind, allowance_ms, forfeit_on_timeout=()):
        if self._clock != NULL:
            raise ValueError("a clock is constructed once")
        self._clock = new GameClock(time_control(kind, allowance_ms, forfeit_on_timeout))

    def __dealloc__(self):
        if self._owner is None:
            del self._clock

    def run(self, uint8_t seat, uint32_t game_ply, double now_ms):
        if self._owner is not None:
            raise ValueError("a view of a host's clock cannot change it")
        self._clock.run(seat, game_ply, now_ms)

    def stop(self, double now_ms):
        if self._owner is not None:
            raise ValueError("a view of a host's clock cannot change it")
        self._clock.stop(now_ms)

    def record(self, uint8_t seat, uint32_t game_ply, uint64_t used_ms):
        """Restore stopped turn-cumulative use."""
        if self._owner is not None:
            raise ValueError("a view of a host's clock cannot change it")
        self._clock.record(seat, game_ply, used_ms)

    def running(self):
        return self._clock.running()

    def actor(self):
        cdef optional[uint8_t] seat = self._clock.actor()
        return seat.value() if seat.has_value() else None

    def used_ms(self, double now_ms):
        return self._clock.used_ms(now_ms)

    def limit_ms(self):
        return self._clock.limit_ms()

    def expired(self, double now_ms):
        return self._clock.expired(now_ms)

    def loses_on_time(self, uint8_t seat):
        return self._clock.loses_on_time(seat)

    def remaining_ms(self, uint8_t seat, double now_ms):
        return self._clock.remaining_ms(seat, now_ms)


cdef Episode episode_view(const NativeTurnEpisode* episode, Catalog catalog, object owner):
    cdef Episode view = Episode.__new__(Episode)
    view.catalog = catalog
    view._episode = <NativeTurnEpisode*>episode
    view._owner = owner
    return view


cdef Clock clock_view(const GameClock* clock, object owner):
    cdef Clock view = Clock.__new__(Clock)
    view._clock = <GameClock*>clock
    view._owner = owner
    return view
