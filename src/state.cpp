#include "splendor/state.hpp"

#include "deck_support.hpp"

#include "splendor/seed.hpp"
#include "splendor/terminal.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <stdexcept>

namespace splendor {
namespace {

ValidationResult invalid(std::string message) {
    return ValidationResult{false, std::move(message)};
}

template <typename T, std::size_t N>
std::size_t sum_array(const std::array<T, N>& values) {
    return std::accumulate(values.begin(), values.end(), std::size_t{0});
}

template <typename Visit>
void for_each_unknown_reserve(const State& state, Visit visit) {
    for (const PlayerState& player : seated(state)) {
        for (const auto& reserve : player.reserves) {
            if (reserve && !reserve->card_id) visit(reserve->tier - 1);
        }
    }
}

bool market_gap(const State& state, const std::size_t tier_index) {
    const auto first = state.market_card_ids.begin() + tier_index * kMarketSlotsPerTier;
    return std::any_of(first, first + kMarketSlotsPerTier, [](const auto card) { return !card; });
}

}  // namespace

std::size_t token_count(const PlayerState& player) noexcept {
    return sum_array(player.tokens);
}

std::size_t reserve_count(const PlayerState& player) noexcept {
    return static_cast<std::size_t>(std::count_if(
        player.reserves.begin(),
        player.reserves.end(),
        [](const auto& value) { return value.has_value(); }));
}

TierCounts tier_counts(const State& state, const Catalog& catalog) {
    TierCounts counts;
    for (std::uint8_t tier = 1; tier <= kTierCount; ++tier) {
        counts.unknown[tier - 1] = (state.unknown_card_ids & catalog.card_ids_for_tier(tier)).size();
    }
    counts.deck = counts.unknown;
    for_each_unknown_reserve(state, [&](std::size_t tier) {
        if (counts.deck[tier] == 0) throw std::logic_error("unknown set is smaller than its concealed reserves");
        --counts.deck[tier];
    });
    return counts;
}

unsigned detail::nonempty_decks(const State& state, const Catalog& catalog) {
    unsigned mask = 0;
    std::array<unsigned, kTierCount> hidden{};
    for_each_unknown_reserve(state, [&](std::size_t tier) { ++hidden[tier]; });
    for (std::uint8_t t = 0; t < kTierCount; ++t) {
        const CardSet unknown = state.unknown_card_ids & catalog.card_ids_for_tier(t + 1);
        // Count only if hidden reserves could exhaust the tier.
        const bool nonempty = hidden[t] == 0 ? !unknown.empty() : unknown.size() > hidden[t];
        mask |= static_cast<unsigned>(nonempty) << t;
    }
    return mask;
}

bool detail::tier_deck_nonempty(const State& state, const Catalog& catalog, const std::uint8_t tier) {
    const CardSet unknown = state.unknown_card_ids & catalog.card_ids_for_tier(tier);
    if (unknown.empty()) return false;
    std::size_t hidden = 0;
    for_each_unknown_reserve(state, [&](const std::size_t t) { hidden += t + 1 == tier; });
    return hidden == 0 || unknown.size() > hidden;
}

bool knows_own_reserves(const State& state, const std::uint8_t seat) noexcept {
    return std::all_of(
        state.players[seat].reserves.begin(), state.players[seat].reserves.end(),
        [](const auto& reserve) { return !reserve || reserve->card_id.has_value(); });
}

bool omniscient(const State& state) noexcept {
    for (std::uint8_t seat = 0; seat < state.player_count; ++seat) {
        if (!knows_own_reserves(state, seat)) return false;
    }
    return true;
}

namespace {

// Whether a seat other than `keeper` carries a concealed identity.
bool others_identify_concealed(const State& state, const std::optional<std::uint8_t> keeper) noexcept {
    for (std::uint8_t seat = 0; seat < state.player_count; ++seat) {
        if (seat == keeper) continue;
        for (const auto& reserve : state.players[seat].reserves) {
            if (reserve && reserve->concealed && reserve->card_id) return true;
        }
    }
    return false;
}

// Moves every concealed identity but `keeper`'s to the unknowns.
State conceal(const State& state, const std::optional<std::uint8_t> keeper) {
    State view = state;
    for (std::uint8_t seat = 0; seat < state.player_count; ++seat) {
        if (seat == keeper) continue;
        for (auto& reserve : view.players[seat].reserves) {
            if (!reserve || !reserve->concealed || !reserve->card_id) continue;
            view.unknown_card_ids.insert(*reserve->card_id);
            reserve->card_id.reset();
        }
    }
    return view;
}

}  // namespace

bool observed_by(const State& state, const std::uint8_t observer) noexcept {
    return observer < state.player_count && knows_own_reserves(state, observer)
        && !others_identify_concealed(state, observer);
}

State observe(const State& state, const std::uint8_t observer) {
    if (observer >= state.player_count) throw std::invalid_argument("observer seat is out of range");
    if (!knows_own_reserves(state, observer)) {
        throw std::invalid_argument("state does not carry the observer's own reserve identities");
    }
    return conceal(state, observer);
}

bool observed_publicly(const State& state) noexcept {
    return !others_identify_concealed(state, std::nullopt);
}

State observe_public(const State& state) { return conceal(state, std::nullopt); }

ValidationResult validate_state(
    const State& state,
    const std::uint32_t max_game_plies,
    const Catalog& catalog,
    const bool require_nonterminal,
    const StateBoundary boundary) {
    const bool intermediate = boundary == StateBoundary::Intermediate;
    if (max_game_plies == 0) return invalid("max_game_plies must be positive");
    if (state.game_ply > max_game_plies) return invalid("game ply exceeds max_game_plies");
    if (!supported_player_count(state.player_count)) return invalid("player count is unsupported");
    const std::uint8_t seats = state.player_count;
    if (state.current_player >= seats || state.starting_player >= seats) {
        return invalid("player index is out of range");
    }
    if (state.current_player != (state.starting_player + state.game_ply) % seats) {
        return invalid("current player does not match starting player and game ply");
    }
    if (state.endgame_triggered != state.endgame_trigger_player.has_value()) {
        return invalid("endgame trigger presence is inconsistent");
    }
    if (state.endgame_trigger_player && *state.endgame_trigger_player >= seats) {
        return invalid("endgame trigger player is out of range");
    }
    if (state.endgame_trigger_player
        && state.players[*state.endgame_trigger_player].prestige < kTargetPrestige) {
        return invalid("endgame trigger player has insufficient prestige");
    }
    if (std::any_of(state.players.begin() + seats, state.players.end(), [](const PlayerState& player) {
            return player != PlayerState{};
        })) {
        return invalid("an unseated player holds game material");
    }
    if (!intermediate && !state.endgame_triggered
        && std::any_of(state.players.begin(), state.players.end(), [](const PlayerState& player) {
               return player.prestige >= kTargetPrestige;
           })) {
        return invalid("target prestige reached before endgame trigger");
    }
    const bool terminal = terminal_facts(state, max_game_plies).has_value();
    if (require_nonterminal && terminal) return invalid("state is terminal");

    CardSet seen_cards = state.unknown_card_ids;
    auto add_card = [&](const std::uint16_t id) -> const char* {
        if (id >= kCardCount) return " card id is unknown";
        if (seen_cards.contains(id)) return " card id is duplicated";
        seen_cards.insert(id);
        return nullptr;
    };
    const auto card_failure = [](const char* zone, const char* reason) {
        return invalid(std::string(zone) + reason);
    };

    std::array<std::size_t, kTierCount> unknown_counts{};
    for (std::uint8_t tier = 1; tier <= kTierCount; ++tier) {
        unknown_counts[tier - 1] = (state.unknown_card_ids & catalog.card_ids_for_tier(tier)).size();
    }
    for (std::size_t index = 0; index < state.market_card_ids.size(); ++index) {
        if (!state.market_card_ids[index]) continue;
        const std::uint16_t id = *state.market_card_ids[index];
        if (const char* reason = add_card(id)) return card_failure("market", reason);
        if (catalog.card(id).tier != index / kMarketSlotsPerTier + 1) {
            return invalid("market card is in the wrong tier");
        }
    }

    std::size_t purchased_count = 0;
    std::size_t claimed_nobles = 0;
    std::array<std::size_t, kTierCount> concealed_counts{};
    for (std::size_t seat = 0; seat < seats; ++seat) {
        const PlayerState& player = state.players[seat];
        const bool acting = intermediate && seat == state.current_player;
        if (token_count(player) > (acting ? kHoldLimit + kMaxTake : kHoldLimit)) {
            return invalid("player exceeds the token limit");
        }
        if (sum_array(player.bonuses) != player.purchased_cards) {
            return invalid("player bonus count does not match purchased cards");
        }
        purchased_count += player.purchased_cards;
        claimed_nobles += player.noble_count;
        for (const auto& reserve : player.reserves) {
            if (!reserve) continue;
            if (reserve->tier < 1 || reserve->tier > kTierCount) {
                return invalid("reserve tier is out of range");
            }
            if (reserve->card_id) {
                if (const char* reason = add_card(*reserve->card_id)) {
                    return card_failure("reserve", reason);
                }
                if (catalog.card(*reserve->card_id).tier != reserve->tier) {
                    return invalid("reserve tier does not match its card");
                }
            } else {
                if (!reserve->concealed) {
                    return invalid("a reserve without an identity must be concealed");
                }
                ++concealed_counts[reserve->tier - 1];
            }
        }
    }
    if (seen_cards.size() + purchased_count != kCardCount) {
        return invalid("card conservation failed");
    }
    for (std::size_t tier = 0; tier < kTierCount; ++tier) {
        if (concealed_counts[tier] > unknown_counts[tier]) {
            return invalid("concealed reserves exceed the unknown cards of their tier");
        }
    }

    const std::size_t nobles = visible_noble_count(seats);
    if (std::any_of(state.noble_ids.begin() + static_cast<std::ptrdiff_t>(nobles), state.noble_ids.end(),
            [](const auto& id) { return id.has_value(); })) {
        return invalid("a noble lies past the seat count's visible slots");
    }
    std::array<bool, kNobleCount> seen_nobles{};
    std::size_t visible_nobles = 0;
    for (const auto id : state.noble_ids) {
        if (!id) continue;
        if (*id >= kNobleCount || seen_nobles[*id]) return invalid("invalid visible noble id");
        static_cast<void>(catalog.noble(*id));
        seen_nobles[*id] = true;
        ++visible_nobles;
    }
    if (visible_nobles + claimed_nobles != nobles) {
        return invalid("noble conservation failed");
    }

    for (std::size_t color = 0; color < kTokenColorCount; ++color) {
        const std::size_t supply =
            color == static_cast<std::size_t>(Color::Gold) ? kGoldSupply : gem_supply(seats);
        std::size_t total = state.bank_tokens[color];
        for (const PlayerState& player : seated(state)) total += player.tokens[color];
        if (total != supply) return invalid("token conservation failed");
    }
    // A game's last turn skips its public refill, leaving one slot its deck could fill.
    std::size_t unfilled = 0;
    for (std::size_t tier = 0; !intermediate && tier < kTierCount; ++tier) {
        if (unknown_counts[tier] == concealed_counts[tier]) continue;
        const auto first = state.market_card_ids.begin() + static_cast<std::ptrdiff_t>(tier * kMarketSlotsPerTier);
        unfilled += static_cast<std::size_t>(
            std::count_if(first, first + kMarketSlotsPerTier, [](const auto card) { return !card; }));
    }
    if (unfilled > (terminal ? 1U : 0U)) return invalid("market has an empty slot while its deck is nonempty");
    return ValidationResult{true, {}};
}

ValidationResult detail::validate_resolved_refills(const State& state, const Catalog& catalog) {
    const TierCounts counts = tier_counts(state, catalog);
    for (std::size_t tier = 0; tier < kTierCount; ++tier) {
        if (counts.deck[tier] && market_gap(state, tier)) {
            return invalid("a market slot is vacant with no pending draw");
        }
    }
    return ValidationResult{true, {}};
}

State initial_state(
    const Catalog& catalog,
    const std::uint8_t player_count,
    const std::uint32_t max_game_plies,
    const std::uint64_t setup_seed) {
    if (!supported_player_count(player_count)) {
        throw std::invalid_argument("player count is unsupported");
    }
    if (max_game_plies == 0) {
        throw std::invalid_argument("max_game_plies must be positive");
    }
    State state;
    state.player_count = player_count;
    state.current_player = 0;
    state.starting_player = 0;
    const std::uint8_t gems = gem_supply(player_count);
    state.bank_tokens = {gems, gems, gems, gems, gems, kGoldSupply};

    std::uint64_t counter = 0;
    std::array<std::uint16_t, kCardCount> ids{};
    for (std::uint8_t tier = 1; tier <= kTierCount; ++tier) {
        const auto& cards = catalog.card_ids_for_tier(tier);
        std::size_t count = 0;
        for (const std::uint16_t id : cards) ids[count++] = id;
        if (count < kMarketSlotsPerTier) throw std::invalid_argument("too few cards to deal a tier");
        for (std::size_t index = count - 1; index > 0; --index) {
            const std::size_t other = random_counter(setup_seed, counter++) % (index + 1);
            std::swap(ids[index], ids[other]);
        }
        for (std::size_t slot = 0; slot < kMarketSlotsPerTier; ++slot) {
            state.market_card_ids[(tier - 1) * kMarketSlotsPerTier + slot] = ids[slot];
        }
        for (std::size_t i = kMarketSlotsPerTier; i < count; ++i) state.unknown_card_ids.insert(ids[i]);
    }

    std::array<std::uint16_t, kNobleCount> noble_ids{};
    std::iota(noble_ids.begin(), noble_ids.end(), std::uint16_t{0});
    for (std::size_t index = noble_ids.size() - 1; index > 0; --index) {
        const std::size_t other = random_counter(setup_seed, counter++) % (index + 1);
        std::swap(noble_ids[index], noble_ids[other]);
    }
    for (std::size_t slot = 0; slot < visible_noble_count(player_count); ++slot) {
        state.noble_ids[slot] = noble_ids[slot];
    }
    return state;
}

}  // namespace splendor
