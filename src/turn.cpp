#include "splendor/turn.hpp"

#include "deck_support.hpp"
#include "purchase_set.hpp"
#include "take_set.hpp"

#include "splendor/detail/payment.hpp"
#include "splendor/detail/turn.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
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

// Reused by CLEANUP and its forced-choice check. Returns and nobles are each
// enumerated in key order, so their Cartesian product needs no sorting.
struct CleanupScratch {
    std::vector<TokenCounts> discards;
    std::vector<std::optional<std::uint8_t>> nobles;
    std::vector<std::uint8_t> eligible;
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
// identities. Construct the rows in bulk; only the twelve targets depend on
// the board. Empty tiers and individual market holes use the sparse path.
constexpr auto kFullReservations = [] {
    std::array<std::array<TurnChoice, kTierCount + kMarketSlotCount>, 2> offers{};
    for (unsigned gold = 0; gold < offers.size(); ++gold) {
        for (unsigned i = 0; i < offers[gold].size(); ++i) {
            auto& primary = offers[gold][i].primary;
            primary.token_delta[kGoldIndex] = static_cast<std::int8_t>(gold);
            if (i < kTierCount) {
                primary.family = PrimaryFamily::ReserveBlind;
                primary.source_tier.emplace(i + 1);
            } else {
                const auto index = i - kTierCount;
                primary.family = PrimaryFamily::ReserveVisible;
                primary.source_tier.emplace(index / kMarketSlotsPerTier + 1);
                primary.source_slot.emplace(index % kMarketSlotsPerTier);
            }
        }
    }
    return offers;
}();

// A purchase's family, seat and source coordinates depend only on its position.
// Copy that part of the row once, then fill the board-dependent fields.
constexpr auto kPurchaseSources = [] {
    std::array<std::array<TurnChoice, kMarketSlotCount>, kMaxPlayers + 1> sources{};
    for (unsigned owner = 0; owner < sources.size(); ++owner) {
        for (unsigned pos = 0; pos < kMarketSlotCount; ++pos) {
            auto& primary = sources[owner][pos].primary;
            primary.source_tier.emplace(pos / kMarketSlotsPerTier + 1);
            if (owner == kMaxPlayers) {
                primary.family = PrimaryFamily::BuyVisible;
                primary.source_slot.emplace(pos % kMarketSlotsPerTier);
            } else {
                primary.family = PrimaryFamily::BuyReserved;
                primary.reserve_owner.emplace(owner);
                primary.reserve_slot.emplace(pos % kMarketSlotsPerTier);
            }
        }
    }
    return sources;
}();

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
    choices.clear();
    if (count == 0) {
        choices.resize(1);
        choices[0].primary.family = PrimaryFamily::PassForced;
        choices[0].eligible_nobles = eligible.current;
        return;
    }
    choices.reserve(count);
    const auto* reserved = kPurchaseSources[state.current_player].data();
    const auto* visible = kPurchaseSources[kMaxPlayers].data();
    for (const auto key : buys) {
        const auto* source = (key & detail::PurchaseSet::kVisibleBuy) ? visible : reserved;
        auto& choice = choices.emplace_back(source[(key >> 10) & 15U]);
        choice.primary.target_card_id.emplace(key & 127U);
        choice.primary.payment = detail::unpack_payment(__builtin_bswap64(key & ~detail::PurchaseSet::kVisibleBuy));
        choice.eligible_nobles = eligible.current | eligible.unlocked[(key >> 7) & 7U];
    }
    if (full_offer) {
        const auto& rows = kFullReservations[state.bank_tokens[kGoldIndex] != 0];
        choices.insert(choices.end(), rows.begin(), rows.end());
        auto* row = choices.data() + buys.size();
        for (unsigned i = 0; i < kMarketSlotCount; ++i) {
            row[kTierCount + i].primary.target_card_id = state.market_card_ids[i];
        }
        if (eligible.current) {
            for (unsigned i = 0; i < rows.size(); ++i) row[i].eligible_nobles = eligible.current;
        }
        takes.append(choices, eligible.current);
        return;
    }
    choices.resize(prefix);
    auto* row = choices.data() + buys.size();
    const auto reservation = [&]() -> Primary& {
        TurnChoice& choice = *row++;
        choice.primary.token_delta[kGoldIndex] = state.bank_tokens[kGoldIndex] != 0;
        choice.eligible_nobles = eligible.current;
        return choice.primary;
    };
    for (; decks != 0; decks &= decks - 1) {
        Primary& primary = reservation();
        primary.family = PrimaryFamily::ReserveBlind;
        primary.source_tier.emplace(std::countr_zero(decks) + 1);
    }
    for (; market; market &= market - 1) {
        const auto index = std::countr_zero(market);
        Primary& primary = reservation();
        primary.family = PrimaryFamily::ReserveVisible;
        primary.source_tier.emplace(index / kMarketSlotsPerTier + 1);
        primary.source_slot.emplace(index % kMarketSlotsPerTier);
        primary.target_card_id = state.market_card_ids[index];
    }
    takes.append(choices, eligible.current);
}

void require_phase(const Decision& decision, const TurnChoice& choice, const DecisionPhase phase) {
    if (decision.phase != phase || choice.phase != phase) {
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
            detail::apply_primary_effect(outcome.state, catalog, choice.primary)) {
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
        // A forced cleanup's terminal facts read prestige, purchases and the ply,
        // never the market or a reserve's identity, so an ending turn is adjudicated
        // before its draw; a public refill is then left undrawn. A continuing turn's
        // adjudication is discarded unread, so it is built in per-thread storage whose
        // buffers each copy reuses.
        thread_local State finished;
        finished = outcome.state;
        if (const std::optional<TerminalFacts> terminal = finish_cleanup(
                finished, cleanup.forced_return, cleanup.forced_noble, max_game_plies,
                catalog)) {
            std::swap(outcome.state, finished);
            outcome.terminal = terminal;
            if (outcome.draw && outcome.draw->kind == DrawKind::Refill) {
                outcome.draw.reset();
                outcome.outcome_card_ids = {};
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
    const detail::CleanupSupport cleanup = detail::cleanup_support(state, catalog);
    if (cleanup.count != outcome.cleanup_count) {
        throw std::logic_error("the draw changed the cleanup support");
    }
    if (cleanup.count == 1) {
        return complete_turn(
            std::move(state), cleanup.forced_return, cleanup.forced_noble, max_game_plies,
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
        decision.state, choice.returned, choice.noble_slot, max_game_plies, catalog);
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
        for (const auto noble : nobles) {
            TurnChoice& choice = choices.emplace_back();
            choice.phase = DecisionPhase::Cleanup;
            for (std::size_t color = 0; color < kTokenColorCount; ++color) {
                choice.returned[color] = static_cast<std::uint8_t>(variant[color]);
            }
            choice.noble_slot = noble;
        }
    }
}

}  // namespace

CleanupSupport cleanup_support(const State& state, const Catalog& catalog) {
    const PlayerState& player = state.players[state.current_player];
    CleanupScratch& scratch = CleanupScratch::local();
    discard_variants(player, TokenCounts{}, scratch.discards);
    scratch.eligible.clear();
    append_eligible_nobles(state, catalog, player.bonuses, scratch.eligible);
    CleanupSupport support;
    support.count = scratch.discards.size() * std::max<std::size_t>(1, scratch.eligible.size());
    if (support.count == 1) {
        for (std::size_t color = 0; color < kTokenColorCount; ++color) {
            support.forced_return[color] = static_cast<std::uint8_t>(scratch.discards.front()[color]);
        }
        if (!scratch.eligible.empty()) support.forced_noble = scratch.eligible.front();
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
    switch (choice.phase) {
        case DecisionPhase::Main:
            output += kMainKeyPrefix;
            append_primary_key(output, choice.primary);
            return;
        case DecisionPhase::Cleanup:
            append_cleanup_key(output, choice.returned, choice.noble_slot);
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
