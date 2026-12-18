#include "splendor/catalog.hpp"

#include "splendor/contracts.hpp"
#include "splendor/json.hpp"
#include "splendor/sha256.hpp"

#include "purchase_key.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace splendor {
namespace {

// A fixed-length array: a catalog row or a gem vector.
const Json::Array& row(const Json& value, const std::size_t size, const char* what) {
    const Json::Array& items = value.as_array(what);
    if (items.size() != size) throw std::invalid_argument(std::string(what) + " has the wrong length");
    return items;
}

Color parse_color(const Json& value) {
    const std::string& name = value.as_string("card bonus");
    for (std::size_t color = 0; color < kGemColorCount; ++color) {
        if (name == kColorNames[color]) return static_cast<Color>(color);
    }
    throw std::invalid_argument("unknown color " + name);
}

std::array<std::uint8_t, kGemColorCount> parse_gems(const Json& value) {
    const Json::Array& items = row(value, kGemColorCount, "gem vector");
    std::array<std::uint8_t, kGemColorCount> gems{};
    for (std::size_t index = 0; index < gems.size(); ++index) {
        gems[index] = static_cast<std::uint8_t>(items[index].as_uint("gem value", 8));
    }
    return gems;
}

// Rows `[id, tier, bonus, prestige, cost]`.
void parse_cards(const Json& value, std::array<Card, kCardCount>& cards) {
    std::size_t index = 0;
    for (const Json& entry : row(value, cards.size(), "cards")) {
        const Json::Array& fields = row(entry, 5, "card row");
        Card& card = cards[index++];
        card.id = static_cast<std::uint16_t>(fields[0].as_uint("card id", 16));
        card.tier = static_cast<std::uint8_t>(fields[1].as_uint("card tier", 8));
        card.bonus = parse_color(fields[2]);
        card.prestige = static_cast<std::uint8_t>(fields[3].as_uint("card prestige", 8));
        card.cost = parse_gems(fields[4]);
    }
}

// Rows `[id, prestige, requirements]`.
void parse_nobles(const Json& value, std::array<Noble, kNobleCount>& nobles) {
    std::size_t index = 0;
    for (const Json& entry : row(value, nobles.size(), "nobles")) {
        const Json::Array& fields = row(entry, 3, "noble row");
        Noble& noble = nobles[index++];
        noble.id = static_cast<std::uint16_t>(fields[0].as_uint("noble id", 16));
        noble.prestige = static_cast<std::uint8_t>(fields[1].as_uint("noble prestige", 8));
        noble.requirements = parse_gems(fields[2]);
    }
}

void check_color_order(const Json& value) {
    const Json::Array& names = row(value, kGemColorCount, "color_order");
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (names[index].as_string("color_order entry") != kColorNames[index]) {
            throw std::invalid_argument("invalid color order");
        }
    }
}

// All nested values are arrays, integers or ASCII names. Only the root object
// needs key ordering for the canonical digest; reuse the validated parse tree.
std::string canonical_catalog(Json& catalog) {
    auto& fields = catalog.as_object("catalog");
    std::sort(fields.begin(), fields.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    return catalog.dump();
}

}  // namespace

Catalog Catalog::load(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("failed to open catalog: " + path.string());
    const std::string bytes{
        std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    Catalog result;
    Json catalog;
    try {
        catalog = Json::parse(bytes);
        catalog.closed({"cards", "catalog_contract", "color_order", "nobles"}, "catalog");
        parse_cards(catalog.at("cards"), result.cards_);
        parse_nobles(catalog.at("nobles"), result.nobles_);
        check_color_order(catalog.at("color_order"));
        result.contract_ = catalog.at("catalog_contract").as_string("catalog_contract");
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("catalog JSON: ") + error.what());
    }
    const auto& contract = result.contract_;
    if (contract.empty() || !std::all_of(contract.begin(), contract.end(), [](const char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.';
        })) {
        throw std::runtime_error("catalog contract must be nonempty [a-z0-9.-]");
    }
    for (std::size_t index = 0; index < result.cards_.size(); ++index) {
        const Card& card = result.cards_[index];
        if (card.id != index || card.tier < 1 || card.tier > kTierCount) {
            throw std::runtime_error("invalid card identity or category");
        }
        result.purchase_words_[index] = detail::purchase_key::catalog_word(card);
        for (unsigned color = 0; color < kGemColorCount; ++color) {
            for (unsigned held = card.cost[color]; held <= Catalog::kMaxBudget; ++held) {
                result.within_budget_[color][held].insert(card.id);
            }
        }
        result.tiers_[card.tier - 1].insert(card.id);
    }
    for (std::size_t index = 0; index < result.nobles_.size(); ++index) {
        const Noble& noble = result.nobles_[index];
        if (noble.id != index) throw std::runtime_error("invalid noble identity");
        const auto& needs = noble.requirements;
        const unsigned total = std::accumulate(needs.begin(), needs.end(), 0U);
        if (index == 0 || total < result.minimum_noble_bonuses_) result.minimum_noble_bonuses_ = total;
    }
    result.payload_sha256_ = Sha256::hex(Sha256::digest(canonical_catalog(catalog)));
    return result;
}

void Catalog::throw_unknown_card() { throw std::out_of_range("unknown card id"); }

void Catalog::throw_unknown_noble() { throw std::out_of_range("unknown noble id"); }

void Catalog::throw_unknown_tier() { throw std::invalid_argument("tier must be 1, 2, or 3"); }

}  // namespace splendor
