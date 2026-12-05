#include "splendor/turn.hpp"

#include "deck_support.hpp"
#include "purchase_set.hpp"
#include "take_set.hpp"

#include "splendor/detail/payment.hpp"
#include "splendor/detail/turn.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace splendor {
namespace {

using detail::TokenCounts;

constexpr std::size_t kGoldIndex = static_cast<std::size_t>(Color::Gold);

ValidationResult invalid(std::string message) {
    return ValidationResult{false, std::move(message)};
}

void require_valid(const ValidationResult& validation, const char* what) {
    if (!validation) throw std::logic_error(std::string(what) + ": " + validation.message);
}

constexpr std::string_view kMainKeyPrefix = "main|";

// Reused by CLEANUP choice enumeration. Returns and nobles are each
// enumerated in key order, so their Cartesian product needs no sorting.
struct CleanupScratch {
    std::vector<TokenCounts> discards;
    std::vector<std::optional<std::uint8_t>> nobles;
    static CleanupScratch& local() {
        thread_local CleanupScratch scratch;
        return scratch;
    }
};

void append_number(std::string& output, const unsigned value) {
    std::array<char, 4> digits;
    const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    output.append(digits.data(), result.ptr);
}

// `cleanup|d=<six returned counts>|n=<slot or ->`.
template <typename Count>
void append_cleanup_key(
    std::string& key,
    const std::array<Count, kTokenColorCount>& returned,
    const std::optional<std::uint8_t> noble_slot) {
    key += "cleanup|d=";
    for (std::size_t color = 0; color < returned.size(); ++color) {
        if (color != 0) key.push_back(',');
        append_number(key, static_cast<std::uint8_t>(returned[color]));
    }
    key += "|n=";
    if (noble_slot) {
        append_number(key, *noble_slot);
    } else {
        key.push_back('-');
    }
}

// A noble already satisfied is eligible after any primary. Otherwise a single
// purchased bonus can unlock it only if exactly one requirement is short by one.
struct EligibleNobles {
    SlotMask current{};
    std::array<SlotMask, kGemColorCount> unlocked{};

    EligibleNobles(const State& state, const Catalog& catalog, const detail::PaymentBudget& budget) {
        // A primary adds at most one bonus; often no noble in the catalog is in reach yet.
        if (state.players[state.current_player].purchased_cards + 1U < catalog.minimum_noble_bonuses()) return;
        for (std::size_t slot = 0; slot < state.noble_ids.size(); ++slot) {
            if (!state.noble_ids[slot]) continue;
            const auto missing = budget.missing_bonuses(catalog.noble(*state.noble_ids[slot]));
            const auto bit = static_cast<SlotMask>(1U << slot);
            if (missing == 0) current |= bit;
            else if ((missing & 0x0101010101ULL) && std::has_single_bit(missing)) {
                unlocked[std::countr_zero(missing) / 8] |= bit;
            }
        }
    }
};

// The source fields of a complete reservation offer never depend on card
// identities. Construct the 8-byte rows in bulk; only the twelve targets depend on
// the board. Empty tiers and individual market holes use the sparse path.
constexpr auto kFullReservations = [] {
    std::array<std::array<TurnChoice, kTierCount + kMarketSlotCount>, 2> offers{};
    for (unsigned gold = 0; gold < offers.size(); ++gold) {
        for (unsigned i = 0; i < offers[gold].size(); ++i) {
            if (i < kTierCount) {
                offers[gold][i] = TurnChoice::reserve_blind(static_cast<std::uint8_t>(i + 1), gold != 0);
            } else {
                const auto index = i - kTierCount;
                offers[gold][i] = TurnChoice::reserve_visible(
                    static_cast<std::uint8_t>(index / kMarketSlotsPerTier + 1),
                    static_cast<std::uint8_t>(index % kMarketSlotsPerTier),
                    0, gold != 0);
            }
        }
    }
    return offers;
}();

// A purchase's family, seat and source coordinates depend only on its position.
// Pre-encode those bits into one 64-bit word per (owner, pos).
constexpr auto kPurchaseSourceBits = [] {
    std::array<std::array<std::uint64_t, kMarketSlotCount>, kMaxPlayers + 1> sources{};
    for (unsigned owner = 0; owner < sources.size(); ++owner) {
        for (unsigned pos = 0; pos < kMarketSlotCount; ++pos) {
            const auto tier = static_cast<std::uint8_t>(pos / kMarketSlotsPerTier + 1);
            const auto slot = static_cast<std::uint8_t>(pos % kMarketSlotsPerTier);
            if (owner == kMaxPlayers) {
                sources[owner][pos] = TurnChoice::buy_visible(tier, slot, 0, {}).raw();
            } else {
                sources[owner][pos] = TurnChoice::buy_reserved(
                    tier, static_cast<std::uint8_t>(owner), slot, 0, {}).raw();
            }
        }
    }
    return sources;
}();

// Packs six low-nibble payment bytes (white in byte 0 .. gold in byte 5) into
// the 24-bit nibble field starting at bit `TurnChoice::kPayloadShift`.
inline std::uint64_t pack_payment_nibbles(const std::uint64_t bytes) noexcept {
    const std::uint64_t pairs =
        ((bytes & 0x0f000f000f00ULL) >> 4) | (bytes & 0x000f000f000fULL);
    const std::uint64_t nibbles =
        (pairs & 0xffULL) | ((pairs >> 8) & 0xff00ULL) | ((pairs >> 16) & 0xff0000ULL);
    return nibbles << TurnChoice::kPayloadShift;
}

void main_choices(const State& state, const Catalog& catalog, std::vector<TurnChoice>& choices) {
    const PlayerState& player = state.players[state.current_player];
    const detail::PaymentBudget budget(player);
    const detail::PurchaseSet purchases(state, catalog, budget);
    const auto buys = purchases.keys();
    unsigned decks = 0;
    unsigned market = 0;
    if (purchases.can_reserve()) {
        decks = detail::nonempty_decks(state, catalog);
        market = purchases.market_mask();
    }
    const detail::TakeSet takes(state);
    constexpr unsigned full = (1U << (kMarketSlotCount + kTierCount)) - 1;
    const auto reserve_mask = (market << kTierCount) | decks;
    const bool full_offer = reserve_mask == full;
    const std::size_t reserve_count = !reserve_mask ? 0 : full_offer ? kTierCount + kMarketSlotCount
                                                                   : std::popcount(reserve_mask);
    const std::size_t prefix = buys.size() + reserve_count;
    const std::size_t count = prefix + takes.size();
    const EligibleNobles eligible(state, catalog, budget);
    if (count == 0) {
        choices.resize(1);
        choices[0] = TurnChoice::pass_forced(eligible.current);
        return;
    }
    choices.resize(prefix);
    choices.reserve(count);
    TurnChoice* out = choices.data();
    const auto* reserved = kPurchaseSourceBits[state.current_player].data();
    const auto* visible = kPurchaseSourceBits[kMaxPlayers].data();
    for (const auto key : buys) {
        const auto* source = (key & detail::PurchaseSet::kVisibleBuy) ? visible : reserved;
        const std::uint64_t pay_bytes = __builtin_bswap64(key & ~detail::PurchaseSet::kVisibleBuy);
        const SlotMask noble = eligible.current | eligible.unlocked[(key >> 7) & 7U];
        const std::uint64_t bits = source[(key >> 10) & 15U]
            | pack_payment_nibbles(pay_bytes)
            | ((key & 127ULL) << TurnChoice::kCardShift)
            | (static_cast<std::uint64_t>(noble) << TurnChoice::kEligibleShift);
        *out++ = TurnChoice(bits);
    }
    const bool has_gold = state.bank_tokens[kGoldIndex] != 0;
    const std::uint64_t noble_bits = static_cast<std::uint64_t>(eligible.current) << TurnChoice::kEligibleShift;
    if (full_offer) {
        const auto& rows = kFullReservations[has_gold];
        for (unsigned i = 0; i < kTierCount; ++i) {
            out[i] = TurnChoice(rows[i].raw() | noble_bits);
        }
        for (unsigned i = 0; i < kMarketSlotCount; ++i) {
            out[kTierCount + i] = TurnChoice(
                rows[kTierCount + i].raw()
                | noble_bits
                | (static_cast<std::uint64_t>(state.market_card_ids[i].raw()) << TurnChoice::kCardShift));
        }
        takes.append(choices, eligible.current);
        return;
    }
    for (; decks != 0; decks &= decks - 1) {
        *out++ = TurnChoice::reserve_blind(
            static_cast<std::uint8_t>(std::countr_zero(decks) + 1), has_gold, eligible.current);
    }
    for (; market; market &= market - 1) {
        const auto index = std::countr_zero(market);
        *out++ = TurnChoice::reserve_visible(
            static_cast<std::uint8_t>(index / kMarketSlotsPerTier + 1),
            static_cast<std::uint8_t>(index % kMarketSlotsPerTier),
            *state.market_card_ids[index], has_gold, eligible.current);
    }
    takes.append(choices, eligible.current);
}

void require_phase(const Decision& decision, const TurnChoice& choice, const DecisionPhase phase) {
    if (decision.phase != phase || choice.phase() != phase) {
        throw std::invalid_argument("turn choice belongs to another phase");
    }
}

// Applies a cleanup's return and noble, then the end-of-turn adjudication with exactly
// one actor transition.
std::optional<TerminalFacts> finish_cleanup(
    State& state,
    const std::array<std::uint8_t, kTokenColorCount>& returned,
    const std::optional<std::uint8_t> noble_slot,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    const std::uint8_t seat = state.current_player;
    std::array<std::int8_t, kTokenColorCount> delta{};
    for (std::size_t color = 0; color < kTokenColorCount; ++color) {
        delta[color] = -static_cast<std::int8_t>(returned[color]);
    }
    detail::apply_token_delta(state, seat, delta);
    detail::claim_noble(state, catalog, seat, noble_slot);
    return detail::finish_turn_state(state, max_game_plies);
}

// Applies the cleanup and completes the turn at its next stable MAIN decision.
TurnStep complete_turn(
    State state,
    const std::array<std::uint8_t, kTokenColorCount>& returned,
    const std::optional<std::uint8_t> noble_slot,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    TurnStep step;
    step.terminal = finish_cleanup(state, returned, noble_slot, max_game_plies, catalog);
    step.decision.state = std::move(state);
    step.decision.phase = DecisionPhase::Main;
    return step;
}

// Counts return vectors for `excess` (1..3) without heap allocation.
// Excess == 1 is the only case reachable after a MAIN reservation (+1 gold).
std::size_t count_discard_variants(
    const std::array<std::uint8_t, kTokenColorCount>& tokens,
    const unsigned excess,
    std::array<std::uint8_t, kTokenColorCount>& forced_return) noexcept {
    if (excess == 0) {
        forced_return = {};
        return 1;
    }
    if (excess == 1) {
        std::size_t nonzero = 0;
        std::size_t last = 0;
        for (std::size_t c = 0; c < kTokenColorCount; ++c) {
            if (tokens[c] != 0) {
                ++nonzero;
                last = c;
            }
        }
        if (nonzero == 1) {
            forced_return = {};
            forced_return[last] = 1;
        }
        return nonzero;
    }
    // Excess >= 2: only possible in intermediate states (e.g. validated CLEANUP inputs).
    std::size_t nonzero = 0;
    std::size_t last = 0;
    for (std::size_t c = 0; c < kTokenColorCount; ++c) {
        if (tokens[c] != 0) {
            ++nonzero;
            last = c;
        }
    }
    if (nonzero == 1) {
        forced_return = {};
        forced_return[last] = static_cast<std::uint8_t>(excess);
        return 1;
    }
    // Small DP over 6 colors for exact count of compositions summing to `excess`.
    std::array<std::size_t, 4> dp{};
    dp[0] = 1;
    for (std::size_t c = 0; c < kTokenColorCount; ++c) {
        const unsigned have = tokens[c];
        if (have == 0) continue;
        for (int s = static_cast<int>(excess); s >= 1; --s) {
            std::size_t ways = dp[static_cast<std::size_t>(s)];
            const int lim = std::min<int>(s, static_cast<int>(have));
            for (int k = 1; k <= lim; ++k) ways += dp[static_cast<std::size_t>(s - k)];
            dp[static_cast<std::size_t>(s)] = ways;
        }
    }
    return dp[excess];
}

}  // namespace

ValidationResult validate_decision(
    const Decision& decision,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    const State& state = decision.state;
    const auto validated = [&](const ValidationResult& result) {
        if (!result) return result;
        // The actor always knows its own reserves: a decision offered to a seat whose
        // reserve identities are missing has no authoritative choice set.
        if (state.current_player < state.player_count && !knows_own_reserves(state, state.current_player)) {
            return invalid("the acting seat's reserve identities are unknown");
        }
        return result;
    };
    switch (decision.phase) {
        case DecisionPhase::Main:
            return validated(validate_state(state, max_game_plies, catalog));
        case DecisionPhase::Cleanup: {
            if (const ValidationResult validation = validated(validate_state(
                    state, max_game_plies, catalog, true, StateBoundary::Intermediate));
                !validation) {
                return validation;
            }
            // The draw is resolved before any cleanup is chosen.
            if (const ValidationResult pending = detail::validate_resolved_draws(state, catalog);
                !pending) {
                return pending;
            }
            if (detail::cleanup_support(state, catalog).count < 2) {
                return invalid("a CLEANUP decision needs more than one joint cleanup");
            }
            return ValidationResult{true, {}};
        }
    }
    return invalid("unknown decision phase");
}

PlayerView observe(const Decision& decision, const std::uint8_t observer) {
    if (observed_by(decision.state, observer)) return PlayerView(&decision, std::nullopt, observer);
    return PlayerView(
        nullptr, Decision{observe(decision.state, observer), decision.phase}, observer);
}

PlayerView observe(Decision&& decision, const std::uint8_t observer) {
    if (observed_by(decision.state, observer)) {
        return PlayerView(nullptr, std::move(decision), observer);
    }
    return PlayerView(
        nullptr, Decision{observe(decision.state, observer), decision.phase}, observer);
}

PlayerView reveal(const Decision& decision) {
    if (!omniscient(decision.state)) {
        throw std::invalid_argument("reveal needs an omniscient decision");
    }
    return PlayerView(&decision, std::nullopt, decision.state.current_player);
}

PlayerView reveal(Decision&& decision) {
    if (!omniscient(decision.state)) {
        throw std::invalid_argument("reveal needs an omniscient decision");
    }
    const std::uint8_t actor = decision.state.current_player;
    return PlayerView(nullptr, std::move(decision), actor);
}

std::vector<TurnChoice> decision_choices(
    const Decision& decision,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    require_valid(validate_decision(decision, max_game_plies, catalog), "invalid decision");
    std::vector<TurnChoice> choices;
    detail::legal_choices(decision, catalog, choices);
    return choices;
}

MainOutcome apply_main(
    const Decision& decision,
    const TurnChoice& choice,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    require_phase(decision, choice, DecisionPhase::Main);
    MainOutcome outcome;
    outcome.state = decision.state;
    if (const std::optional<OwedDraw> owed =
            detail::apply_primary_effect(outcome.state, catalog, choice)) {
        outcome.draw = owed;
        outcome.outcome_card_ids = outcome.state.unknown_card_ids & catalog.card_ids_for_tier(owed->tier);
    }
    // Returns read token counts and eligibility reads bonuses; no drawn card changes
    // either, so the cleanup support is known before the draw.
    const detail::CleanupSupport cleanup = detail::cleanup_support(outcome.state, catalog);
    if (cleanup.count == 0) throw std::logic_error("a primary effect has no cleanup");
    outcome.cleanup_count = cleanup.count;
    outcome.forced_return = cleanup.forced_return;
    outcome.forced_noble = cleanup.forced_noble;
    if (cleanup.count == 1) {
        // Only adjudicate early when this turn can actually end the game (ply cap, or
        // closing seat with endgame already triggered or reachable via the forced noble).
        const State& st = outcome.state;
        const bool may_terminate = st.game_ply + 1 >= max_game_plies
            || (closes_round(st)
                && (st.endgame_triggered
                    || st.players[st.current_player].prestige
                           + (cleanup.forced_noble
                                  ? catalog.noble(*st.noble_ids[*cleanup.forced_noble]).prestige
                                  : 0U)
                           >= kTargetPrestige));
        if (may_terminate) {
            State finished = outcome.state;
            if (const std::optional<TerminalFacts> terminal = finish_cleanup(
                    finished, cleanup.forced_return, cleanup.forced_noble, max_game_plies,
                    catalog)) {
                outcome.state = std::move(finished);
                outcome.terminal = terminal;
                if (outcome.draw && outcome.draw->kind == DrawKind::Refill) {
                    outcome.draw.reset();
                    outcome.outcome_card_ids = {};
                }
            }
        }
    }
    return outcome;
}

namespace {

// `resolve_main` from the outcome's state, owned by the caller.
TurnStep resolve_state(
    State state,
    const MainOutcome& outcome,
    const std::optional<std::uint16_t> drawn_card,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    if (drawn_card.has_value() != outcome.draw.has_value()) {
        throw std::invalid_argument("a drawn card is required exactly when a draw is owed");
    }
    if (drawn_card) detail::place_draw(state, catalog, *outcome.draw, *drawn_card);
    if (outcome.terminal) {
        TurnStep step;
        step.decision = Decision{std::move(state), DecisionPhase::Main};
        step.terminal = outcome.terminal;
        return step;
    }
    if (outcome.cleanup_count == 1) {
        return complete_turn(
            std::move(state), outcome.forced_return, outcome.forced_noble, max_game_plies,
            catalog);
    }
    TurnStep step;
    step.decision.state = std::move(state);
    step.decision.phase = DecisionPhase::Cleanup;
    return step;
}

}  // namespace

TurnStep resolve_main(
    const MainOutcome& outcome,
    const std::optional<std::uint16_t> drawn_card,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    return resolve_state(outcome.state, outcome, drawn_card, max_game_plies, catalog);
}

TurnStep resolve_main(
    MainOutcome&& outcome,
    const std::optional<std::uint16_t> drawn_card,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    // The parameter takes the state before the body runs, which reads only the rest.
    return resolve_state(std::move(outcome.state), outcome, drawn_card, max_game_plies, catalog);
}

TurnStep apply_cleanup(
    const Decision& decision,
    const TurnChoice& choice,
    const std::uint32_t max_game_plies,
    const Catalog& catalog) {
    require_phase(decision, choice, DecisionPhase::Cleanup);
    return complete_turn(
        decision.state, choice.returned(), choice.noble_slot(), max_game_plies, catalog);
}

std::string_view decision_phase_name(const DecisionPhase phase) {
    return phase == DecisionPhase::Main ? "main" : "cleanup";
}

std::string choice_key(const TurnChoice& choice) {
    std::string key;
    detail::append_choice_key(key, choice);
    return key;
}

const TurnChoice& find_choice(
    const std::vector<TurnChoice>& choices,
    const std::string_view action_key) {
    const auto found = std::partition_point(
        choices.begin(), choices.end(),
        [&](const TurnChoice& choice) { return choice_key(choice) < action_key; });
    if (found == choices.end() || choice_key(*found) != action_key) {
        throw std::invalid_argument(
            "action key is not a legal choice of this decision: " + std::string(action_key));
    }
    return *found;
}

namespace detail {

namespace {

void fill_cleanup_choices(
    const State& state,
    const Catalog& catalog,
    std::vector<TurnChoice>& choices) {
    const PlayerState& player = state.players[state.current_player];
    CleanupScratch& scratch = CleanupScratch::local();
    std::vector<TokenCounts>& returns = scratch.discards;
    discard_variants(player, TokenCounts{}, returns);
    std::vector<std::optional<std::uint8_t>>& nobles = scratch.nobles;
    noble_choices(state, catalog, player.bonuses, nobles);
    choices.clear();
    choices.reserve(returns.size() * nobles.size());
    for (const TokenCounts& variant : returns) {
        std::array<std::uint8_t, kTokenColorCount> returned{};
        for (std::size_t color = 0; color < kTokenColorCount; ++color) {
            returned[color] = static_cast<std::uint8_t>(variant[color]);
        }
        for (const auto noble : nobles) {
            choices.push_back(TurnChoice::cleanup(returned, noble));
        }
    }
}

}  // namespace

CleanupSupport cleanup_support(const State& state, const Catalog& catalog) {
    const PlayerState& player = state.players[state.current_player];
    CleanupSupport support;
    unsigned total = 0;
    for (const std::uint8_t count : player.tokens) total += count;
    const unsigned excess = total > 10U ? total - 10U : 0U;
    const std::size_t discard_count =
        excess <= 3U ? count_discard_variants(player.tokens, excess, support.forced_return) : 0U;
    SlotMask noble_mask = 0;
    if (player.purchased_cards >= catalog.minimum_noble_bonuses()) {
        noble_mask = eligible_noble_mask(state, catalog, player.bonuses);
    }
    const std::size_t eligible_count = static_cast<std::size_t>(std::popcount(noble_mask));
    support.count = discard_count * std::max<std::size_t>(1, eligible_count);
    if (support.count == 1 && eligible_count == 1) {
        support.forced_noble = static_cast<std::uint8_t>(std::countr_zero(noble_mask));
    }
    return support;
}

void legal_choices(
    const Decision& decision,
    const Catalog& catalog,
    std::vector<TurnChoice>& choices) {
    switch (decision.phase) {
        case DecisionPhase::Main:
            main_choices(decision.state, catalog, choices);
            return;
        case DecisionPhase::Cleanup:
            fill_cleanup_choices(decision.state, catalog, choices);
            return;
    }
    throw std::invalid_argument("unknown decision phase");
}

void append_choice_key(std::string& output, const TurnChoice& choice) {
    switch (choice.phase()) {
        case DecisionPhase::Main:
            output += kMainKeyPrefix;
            append_primary_key(output, choice.primary());
            return;
        case DecisionPhase::Cleanup:
            append_cleanup_key(output, choice.returned(), choice.noble_slot());
            return;
    }
    throw std::invalid_argument("unknown decision phase");
}

void token_takes(const State& state, std::vector<TokenCounts>& takes) {
    takes.clear();
    std::array<std::size_t, kGemColorCount> colors{};
    std::size_t available = 0;
    for (std::size_t color = 0; color < kGemColorCount; ++color) {
        if (state.bank_tokens[color] != 0) colors[available++] = color;
    }
    if (available > 3) {
        // Every three distinct available colours, in lexicographic index order.
        for (std::size_t first = 0; first < available; ++first) {
            for (std::size_t second = first + 1; second < available; ++second) {
                for (std::size_t third = second + 1; third < available; ++third) {
                    TokenCounts take{};
                    take[colors[first]] = 1;
                    take[colors[second]] = 1;
                    take[colors[third]] = 1;
                    takes.push_back(take);
                }
            }
        }
    } else if (available != 0) {
        // Three or fewer available colours: the one take of each of them.
        TokenCounts take{};
        for (std::size_t index = 0; index < available; ++index) take[colors[index]] = 1;
        takes.push_back(take);
    }
    for (std::size_t color = 0; color < kGemColorCount; ++color) {
        if (state.bank_tokens[color] < 4) continue;
        TokenCounts take{};
        take[color] = 2;
        takes.push_back(take);
    }
}

ValidationResult validate_resolved_draws(const State& state, const Catalog& catalog) {
    const TierCounts counts = tier_counts(state, catalog);
    for (std::size_t tier = 0; tier < kTierCount; ++tier) {
        const bool gap = std::any_of(
            state.market_card_ids.begin() + tier * kMarketSlotsPerTier,
            state.market_card_ids.begin() + (tier + 1) * kMarketSlotsPerTier,
            [](const auto& value) { return !value.has_value(); });
        if (gap && counts.deck[tier] != 0) {
            return invalid("a market slot is vacant with no pending draw");
        }
    }
    const PlayerState& actor = state.players[state.current_player];
    if (std::any_of(actor.reserves.begin(), actor.reserves.end(), [](const auto& reserve) {
            return reserve && !reserve->card_id;
        })) {
        return invalid("the actor's blind reservation awaits its draw");
    }
    return ValidationResult{true, {}};
}

}  // namespace detail

}  // namespace splendor
