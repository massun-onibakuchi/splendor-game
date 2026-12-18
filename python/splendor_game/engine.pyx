# distutils: language = c++
"""Native game, observation, clock and referee bindings."""
from libcpp.string cimport string
from libcpp.vector cimport vector
from libcpp.optional cimport optional
from libc.stdint cimport int8_t, int64_t, uint8_t, uint16_t, uint32_t, uint64_t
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
    #include "splendor/referee.hpp"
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

cdef extern from "splendor/referee.hpp" namespace "splendor":
    cppclass GameSetup:
        uint8_t player_count
        uint32_t max_game_plies
        uint64_t setup_seed
        uint64_t episode_seed
    cppclass NativeReferee "splendor::Referee":
        NativeReferee(const NativeCatalog&, const GameSetup&, optional[NativeTimeControl]) except +
        const NativeTurnEpisode& episode()
        size_t decision()
        bint running()
        bint finished()
        bint eliminated(uint8_t) except +
        int64_t elapsed_ms(size_t) except +
        bint overtime(size_t) except +
        void run(double) except +
        void stop(double)
        bint adjudicate(double) except +
        bint forfeit(uint8_t, double) except +
        void end(double) except +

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
    static bool splendor_observation_finished(const splendor::Observation& observation) {
        return splendor::terminal_facts(observation.decision.state, observation.max_game_plies).has_value();
    }
    // A finished position has no choices; elsewhere only the acting seat's observation does.
    static std::vector<splendor::TurnChoice> splendor_observation_choices(
        const splendor::Observation& observation, const splendor::Catalog& catalog) {
        std::vector<splendor::TurnChoice> choices;
        if (splendor_observation_finished(observation)) return choices;
        if (observation.observer != observation.decision.state.current_player) {
            throw std::invalid_argument("only the acting seat's observation has legal choices");
        }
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
        std::vector<double> utilities;
    };
    static SplendorResult splendor_episode_result(const splendor::TurnEpisode& episode) {
        if (!episode.terminal()) throw std::invalid_argument("an unfinished episode has no result");
        const splendor::TerminalFacts& terminal = *episode.terminal();
        SplendorResult out;
        out.reason = splendor::match_termination_name(splendor::match_termination(terminal.reason));
        const auto utilities = splendor::terminal_utilities(terminal);
        for (std::uint8_t seat = 0; seat < terminal.player_count; ++seat) {
            if (splendor::contains(terminal.winners, seat)) out.winners.push_back(seat);
            out.final_prestige.push_back(terminal.final_prestige[seat]);
            out.purchased_cards.push_back(terminal.purchased_cards[seat]);
            out.utilities.push_back(utilities[seat]);
        }
        return out;
    }
    struct SplendorMatchResult {
        std::string reason;
        std::vector<int> final_prestige;
        std::vector<int> purchased_cards;
        std::vector<int> eliminated;
        std::vector<int> placements;
    };
    static std::optional<SplendorMatchResult> splendor_referee_result(const splendor::Referee& referee) {
        if (!referee.result()) return std::nullopt;
        const splendor::MatchResult& result = *referee.result();
        SplendorMatchResult out;
        out.reason = splendor::match_termination_name(result.reason);
        const auto placements = splendor::match_placements(result);
        for (std::uint8_t seat = 0; seat < result.player_count; ++seat) {
            out.final_prestige.push_back(result.final_prestige[seat]);
            out.purchased_cards.push_back(result.purchased_cards[seat]);
            out.placements.push_back(placements[seat]);
        }
        for (const splendor::Elimination& elimination : referee.eliminations()) out.eliminated.push_back(elimination.seat);
        return out;
    }
    struct SplendorElimination {
        int seat{};
        std::string cause;
        std::size_t decision{};
    };
    static std::vector<SplendorElimination> splendor_referee_eliminations(const splendor::Referee& referee) {
        std::vector<SplendorElimination> out;
        for (const splendor::Elimination& elimination : referee.eliminations()) {
            out.push_back({elimination.seat, std::string(splendor::elimination_cause_name(elimination.cause)),
                           elimination.decision});
        }
        return out;
    }
    static const splendor::GameClock* splendor_referee_clock(const splendor::Referee& referee) {
        return referee.clock() ? &*referee.clock() : nullptr;
    }
    // Empty when accepted.
    static std::string splendor_referee_submit(
        splendor::Referee& referee, std::uint8_t seat, std::size_t decision, const std::string& key, double now_ms) {
        const std::optional<splendor::Refusal> refusal = referee.submit(seat, decision, key, now_ms);
        return refusal ? std::string(splendor::refusal_name(*refusal)) : std::string();
    }
    static std::string splendor_referee_record(const splendor::Referee& referee, std::optional<double> now_ms) {
        return referee.record(now_ms).dump();
    }
    static splendor::Referee* splendor_referee_restore(const std::string& text, const splendor::Catalog& catalog) {
        return splendor::Referee::restore(catalog, splendor::Json::parse(text)).release();
    }
    static std::string splendor_timeout_name(splendor::TimeoutRule rule) {
        return std::string(splendor::timeout_rule_name(rule));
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
    bint splendor_observation_finished(const NativeObservation&) except +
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
        vector[double] utilities
    SplendorResult splendor_episode_result(const NativeTurnEpisode&) except +
    cppclass SplendorMatchResult:
        string reason
        vector[int] final_prestige
        vector[int] purchased_cards
        vector[int] eliminated
        vector[int] placements
    optional[SplendorMatchResult] splendor_referee_result(const NativeReferee&) except +
    cppclass SplendorElimination:
        int seat
        string cause
        size_t decision
    vector[SplendorElimination] splendor_referee_eliminations(const NativeReferee&) except +
    const GameClock* splendor_referee_clock(const NativeReferee&)
    string splendor_referee_submit(NativeReferee&, uint8_t, size_t, const string&, double) except +
    string splendor_referee_record(const NativeReferee&, optional[double]) except +
    NativeReferee* splendor_referee_restore(const string&, const NativeCatalog&) except +
    string splendor_timeout_name(TimeoutRule)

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
# What running out of time does: eliminate the seat, or only mark its late decision.
TIMEOUT_RULES = (splendor_timeout_name(TimeoutRule.Eliminate).decode("ascii"),
                 splendor_timeout_name(TimeoutRule.Flag).decode("ascii"))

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
        raise ValueError("a view of a referee's episode cannot change it")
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


cdef class TimeControl:
    """Fischer time: each seat's bank starts at initial_ms and gains increment_ms as its turn
    starts. Running out eliminates the seat ("eliminate") or only marks its late decision ("flag")."""

    def __init__(self, uint64_t initial_ms, uint64_t increment_ms=0, str timeout="eliminate"):
        cdef ValidationResult result
        if timeout not in TIMEOUT_RULES:
            raise ValueError("timeout must be eliminate or flag")
        self.initial_ms = initial_ms
        self.increment_ms = increment_ms
        self.timeout = timeout
        result = validate_time_control(native_time_control(self))
        if not result.valid:
            raise ValueError(result.message.decode("utf-8"))

    def __eq__(self, other):
        if not isinstance(other, TimeControl):
            return NotImplemented
        return self._fields() == (<TimeControl>other)._fields()

    def __hash__(self):
        return hash(self._fields())

    def __repr__(self):
        return f"TimeControl({self.initial_ms}, {self.increment_ms}, {self.timeout!r})"

    cdef tuple _fields(self):
        return (self.initial_ms, self.increment_ms, self.timeout)


cdef NativeTimeControl native_time_control(TimeControl control):
    cdef NativeTimeControl native
    native.initial_ms = control.initial_ms
    native.increment_ms = control.increment_ms
    native.timeout = TimeoutRule.Eliminate if control.timeout == TIMEOUT_RULES[0] else TimeoutRule.Flag
    return native


cdef TimeControl _time_control(const NativeTimeControl& native):
    return TimeControl(native.initial_ms, native.increment_ms,
                       TIMEOUT_RULES[0] if native.timeout == TimeoutRule.Eliminate else TIMEOUT_RULES[1])


cdef class Result:
    """How a finished episode ended under the game's outcome law: winners and seat utilities, none
    at the ply cap. Seat tuples hold the seated seats."""
    cdef readonly str reason
    cdef readonly tuple winners
    cdef readonly tuple final_prestige
    cdef readonly tuple purchased_cards
    cdef readonly tuple utilities

    def __eq__(self, other):
        if not isinstance(other, Result):
            return NotImplemented
        return self._fields() == (<Result>other)._fields()

    def __hash__(self):
        return hash(self._fields())

    def __repr__(self):
        return (f"Result(reason={self.reason!r}, winners={self.winners!r}, "
                f"final_prestige={self.final_prestige!r})")

    cdef tuple _fields(self):
        return (self.reason, self.winners, self.final_prestige, self.purchased_cards, self.utilities)


cdef Result _result(const SplendorResult& native):
    cdef Result result = Result.__new__(Result)
    result.reason = native.reason.decode("ascii")
    result.winners = tuple(native.winners)
    result.final_prestige = tuple(native.final_prestige)
    result.purchased_cards = tuple(native.purchased_cards)
    result.utilities = tuple(native.utilities)
    return result


cdef class MatchResult:
    """How a refereed game finished, for ratings: `placements` rank seats never eliminated first,
    later eliminations ahead of earlier ones. A target finish ranks the seats still playing by
    prestige, then fewer purchased cards; at the ply cap or an `ended` game they share a place.
    Equal seats share a place. `eliminated` lists seats in elimination order; `reason` is `ended`
    when the referee ended the game before a terminal position."""
    cdef readonly str reason
    cdef readonly tuple final_prestige
    cdef readonly tuple purchased_cards
    cdef readonly tuple eliminated
    cdef readonly tuple placements

    def __eq__(self, other):
        if not isinstance(other, MatchResult):
            return NotImplemented
        return self._fields() == (<MatchResult>other)._fields()

    def __hash__(self):
        return hash(self._fields())

    def __repr__(self):
        return (f"MatchResult(reason={self.reason!r}, placements={self.placements!r}, "
                f"eliminated={self.eliminated!r})")

    cdef tuple _fields(self):
        return (self.reason, self.final_prestige, self.purchased_cards, self.eliminated, self.placements)


cdef class Observation:
    """A position, the pending decision or a finished game's final position, as a seat or the
    public (observer None) knows it: what a referee sends and a participant decodes
    (`splendor-observation-v1`). Decoding validates."""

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
    def finished(self):
        """Whether this is a finished game's final position."""
        return splendor_observation_finished(self._observation)

    @property
    def acting(self):
        """Whether the observer decides here, so the observation has legal choices."""
        return not self.finished and self.observer == self.current_player

    @property
    def game_ply(self):
        return splendor_observation_ply(self._observation)

    @property
    def max_game_plies(self):
        return self._observation.max_game_plies

    def choices(self):
        """The acting seat's legal keys, in the referee's choice order; none once finished."""
        return _keys(splendor_observation_choices(self._observation, self.catalog._catalog[0]))

    def choice_table(self):
        """`Episode.choice_table` of the acting seat's decision."""
        if self.finished:
            raise ValueError("a finished game has no decision")
        return _choice_table(splendor_observation_choices(self._observation, self.catalog._catalog[0]))

    def action_space(self):
        """`Episode.action_space` of the acting seat's decision."""
        if self.finished:
            raise ValueError("a finished game has no decision")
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
        """The current position, pending or final, as `observer`, a seat or None for the public, knows it."""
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
        """The finished episode's Result."""
        return _result(splendor_episode_result(self._episode[0]))

    def select(self, str action_key):
        """Reject invalid keys without mutation."""
        _require_owned(self)
        splendor_select_key(self._episode[0], action_key.encode("ascii"))

    def select_index(self, size_t index):
        """Select by legal choice index."""
        _require_owned(self)
        self._episode.select(index)


cdef class Referee:
    """One refereed game (docs/specs/arena.md): decisions by number, Fischer time adjudicated
    before any key, eliminations as match facts and the record that replays it. Starts stopped.
    An eliminated seat stays in the game: decide for it through submit, or end() the game."""
    cdef NativeReferee* _referee
    cdef readonly Catalog catalog

    def __init__(self, Catalog catalog not None, uint8_t player_count, uint32_t max_game_plies,
                 uint64_t setup_seed, uint64_t episode_seed, TimeControl time_control=None):
        cdef GameSetup setup
        cdef optional[NativeTimeControl] control
        if self._referee != NULL:
            raise ValueError("a referee is constructed once")
        setup.player_count = player_count
        setup.max_game_plies = max_game_plies
        setup.setup_seed = setup_seed
        setup.episode_seed = episode_seed
        if time_control is not None:
            control.emplace(native_time_control(time_control))
        self.catalog = catalog
        self._referee = new NativeReferee(catalog._catalog[0], setup, control)

    def __dealloc__(self):
        del self._referee

    @staticmethod
    def restore(Catalog catalog not None, str record):
        """A `splendor-game-record-v1` game replayed and verified: stopped at its pending decision,
        or finished."""
        cdef Referee referee = Referee.__new__(Referee)
        referee.catalog = catalog
        referee._referee = splendor_referee_restore(record.encode("utf-8"), catalog._catalog[0])
        return referee

    @property
    def episode(self):
        """Read-only positions, legal choices and history."""
        return episode_view(&self._referee.episode(), self.catalog, self)

    @property
    def clock(self):
        """Read-only clock, or None for an untimed game."""
        cdef const GameClock* clock = splendor_referee_clock(self._referee[0])
        return None if clock == NULL else clock_view(clock, self)

    def decision(self):
        """The pending decision's number: the decisions made so far."""
        return self._referee.decision()

    def running(self):
        return self._referee.running()

    def finished(self):
        return self._referee.finished()

    def result(self):
        """The finished game's MatchResult, or None."""
        cdef optional[SplendorMatchResult] native = splendor_referee_result(self._referee[0])
        if not native.has_value():
            return None
        cdef MatchResult result = MatchResult.__new__(MatchResult)
        result.reason = native.value().reason.decode("ascii")
        result.final_prestige = tuple(native.value().final_prestige)
        result.purchased_cards = tuple(native.value().purchased_cards)
        result.eliminated = tuple(native.value().eliminated)
        result.placements = tuple(native.value().placements)
        return result

    def eliminations(self):
        """`(seat, cause, decision)` per elimination in order; cause is `timeout` or `forfeit`."""
        return tuple(
            (entry.seat, entry.cause.decode("ascii"), entry.decision)
            for entry in splendor_referee_eliminations(self._referee[0])
        )

    def eliminated(self, uint8_t seat):
        return self._referee.eliminated(seat)

    def elapsed_ms(self, size_t decision):
        """A timed game's charged time on a made decision."""
        return self._referee.elapsed_ms(decision)

    def overtime(self, size_t decision):
        """Whether a made decision came after its seat's time ran out."""
        return self._referee.overtime(decision)

    def run(self, double now_ms):
        """Start or resume the pending decision's clock; submissions are accepted while running."""
        self._referee.run(now_ms)

    def stop(self, double now_ms):
        self._referee.stop(now_ms)

    def adjudicate(self, double now_ms):
        """Eliminate the pending actor once its time has run out; True when this call did."""
        return self._referee.adjudicate(now_ms)

    def submit(self, uint8_t seat, size_t decision, str key, double now_ms):
        """Apply `key` for `seat` at decision number `decision` after adjudicating time. Returns
        None when accepted, else why it was refused: finished, stopped, timed_out, stale_decision,
        not_actor or illegal_key."""
        cdef string refusal = splendor_referee_submit(
            self._referee[0], seat, decision, key.encode("utf-8"), now_ms)
        return refusal.decode("ascii") if refusal.size() else None

    def forfeit(self, uint8_t seat, double now_ms):
        """Eliminate a seat still in play, such as on resignation or a lost connection."""
        return self._referee.forfeit(seat, now_ms)

    def end(self, double now_ms):
        """End the game before a terminal position, on its standings."""
        self._referee.end(now_ms)

    def record(self, now_ms=None):
        """The `splendor-game-record-v1` JSON; a running clock needs `now_ms`. Its seeds fix every
        draw: publish it only once the game is finished."""
        cdef optional[double] now
        cdef double moment
        if now_ms is not None:
            moment = now_ms
            now.emplace(moment)
        return splendor_referee_record(self._referee[0], now).decode("utf-8")


cdef class Clock:
    """A read-only view of a referee's Fischer clock. Caller supplies monotonic milliseconds."""

    def __init__(self):
        raise TypeError("clocks are views of a referee's or host's clock")

    @property
    def time_control(self):
        return _time_control(self._clock.control())

    def running(self):
        return self._clock.running()

    def actor(self):
        cdef optional[uint8_t] seat = self._clock.actor()
        return seat.value() if seat.has_value() else None

    def used_ms(self, double now_ms):
        """This turn's use."""
        return self._clock.used_ms(now_ms)

    def limit_ms(self):
        """This turn's allowance: the bank when the turn started, plus the increment."""
        return self._clock.limit_ms()

    def expired(self, double now_ms):
        return self._clock.expired(now_ms)

    def remaining_ms(self, uint8_t seat, double now_ms):
        """The actor's time left this turn; another seat's bank before its next increment."""
        return self._clock.remaining_ms(seat, now_ms)

    def own_turns(self):
        """Earlier turns completed by the current seat."""
        return self._clock.own_turns()


cdef Episode episode_view(const NativeTurnEpisode* episode, Catalog catalog, object owner):
    cdef Episode view = Episode.__new__(Episode)
    view.catalog = catalog
    view._episode = <NativeTurnEpisode*>episode
    view._owner = owner
    return view


cdef Clock clock_view(const GameClock* clock, object owner):
    cdef Clock view = Clock.__new__(Clock)
    view._clock = clock
    view._owner = owner
    return view
