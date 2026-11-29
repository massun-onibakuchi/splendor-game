#include "splendor/catalog.hpp"

#include "splendor/contracts.hpp"
#include "splendor/json.hpp"
#include "splendor/sha256.hpp"

#include "purchase_set.hpp"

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
    if (name == "white") return Color::White;
    if (name == "blue") return Color::Blue;
    if (name == "green") return Color::Green;
    if (name == "red") return Color::Red;
    if (name == "black") return Color::Black;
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
std::vector<Card> parse_cards(const Json& value) {
    std::vector<Card> cards;
    for (const Json& entry : value.as_array("cards")) {
        const Json::Array& fields = row(entry, 5, "card row");
        Card card;
        card.id = static_cast<std::uint16_t>(fields[0].as_uint("card id", 16));
        card.tier = static_cast<std::uint8_t>(fields[1].as_uint("card tier", 8));
        card.bonus = parse_color(fields[2]);
        card.prestige = static_cast<std::uint8_t>(fields[3].as_uint("card prestige", 8));
        card.cost = parse_gems(fields[4]);
        cards.push_back(card);
    }
    return cards;
}

// Rows `[id, prestige, requirements]`.
std::vector<Noble> parse_nobles(const Json& value) {
    std::vector<Noble> nobles;
    for (const Json& entry : value.as_array("nobles")) {
        const Json::Array& fields = row(entry, 3, "noble row");
        Noble noble;
        noble.id = static_cast<std::uint16_t>(fields[0].as_uint("noble id", 16));
        noble.prestige = static_cast<std::uint8_t>(fields[1].as_uint("noble prestige", 8));
        noble.requirements = parse_gems(fields[2]);
        nobles.push_back(noble);
    }
    return nobles;
}

void check_color_order(const Json& value) {
    constexpr std::array expected{"white", "blue", "green", "red", "black"};
    const Json::Array& names = row(value, expected.size(), "color_order");
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (names[index].as_string("color_order entry") != expected[index]) {
            throw std::invalid_argument("invalid color order");
        }
    }
}

std::string_view color_name(const Color color) {
    switch (color) {
        case Color::White: return "white";
        case Color::Blue: return "blue";
        case Color::Green: return "green";
        case Color::Red: return "red";
        case Color::Black: return "black";
        case Color::Gold: return "gold";
    }
    throw std::logic_error("invalid color");
}

std::string canonical_catalog(
    const std::string_view contract,
    const std::array<Card, kCardCount>& cards,
    const std::array<Noble, kNobleCount>& nobles) {
    std::string out = "{\"cards\":[";
    for (std::size_t index = 0; index < cards.size(); ++index) {
        if (index != 0) out.push_back(',');
        const Card& card = cards[index];
        out += "[" + std::to_string(card.id) + "," + std::to_string(card.tier) + ",\"";
        out += color_name(card.bonus);
        out += "\"," + std::to_string(card.prestige) + ",[";
        for (std::size_t color = 0; color < card.cost.size(); ++color) {
            if (color != 0) out.push_back(',');
            out += std::to_string(card.cost[color]);
        }
        out += "]]";
    }
    out += "],\"catalog_contract\":\"";
    out += contract;
    out += "\",\"color_order\":[\"white\",\"blue\",\"green\",\"red\",\"black\"],\"nobles\":[";
    for (std::size_t index = 0; index < nobles.size(); ++index) {
        if (index != 0) out.push_back(',');
        const Noble& noble = nobles[index];
        out += "[" + std::to_string(noble.id) + "," + std::to_string(noble.prestige) + ",[";
        for (std::size_t color = 0; color < noble.requirements.size(); ++color) {
            if (color != 0) out.push_back(',');
            out += std::to_string(noble.requirements[color]);
        }
        out += "]]";
    }
    out += "]}";
    return out;
}

}  // namespace

Catalog Catalog::load(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("failed to open catalog: " + path.string());
    const std::string bytes{
        std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    std::vector<Card> cards;
    std::vector<Noble> nobles;
    std::string contract;
    try {
        const Json catalog = Json::parse(bytes);
        catalog.closed({"cards", "catalog_contract", "color_order", "nobles"}, "catalog");
        cards = parse_cards(catalog.at("cards"));
        nobles = parse_nobles(catalog.at("nobles"));
        check_color_order(catalog.at("color_order"));
        contract = catalog.at("catalog_contract").as_string("catalog_contract");
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("catalog JSON: ") + error.what());
    }
    // The canonical payload embeds the name unescaped.
    if (contract.empty() || !std::all_of(contract.begin(), contract.end(), [](const char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.';
        })) {
        throw std::runtime_error("catalog contract must be nonempty [a-z0-9.-]");
    }
    if (cards.size() != kCardCount || nobles.size() != kNobleCount) {
        throw std::runtime_error("catalog row count does not match its contract");
    }

    Catalog result;
    for (std::size_t index = 0; index < cards.size(); ++index) {
        const Card& card = cards[index];
        if (card.id != index || card.tier < 1 || card.tier > 3 || card.bonus == Color::Gold) {
            throw std::runtime_error("invalid card identity or category");
        }
        result.cards_[index] = card;
        result.purchase_words_[index] = detail::PurchaseSet::catalog_word(card);
        for (unsigned color = 0; color < kGemColorCount; ++color) {
            for (unsigned held = card.cost[color]; held <= Catalog::kMaxBudget; ++held) {
                result.within_budget_[color][held].insert(card.id);
            }
        }
        result.tiers_[card.tier - 1].insert(card.id);
    }
    for (std::size_t index = 0; index < nobles.size(); ++index) {
        if (nobles[index].id != index) throw std::runtime_error("invalid noble identity");
        result.nobles_[index] = nobles[index];
        const auto& needs = nobles[index].requirements;
        const unsigned total = std::accumulate(needs.begin(), needs.end(), 0U);
        if (index == 0 || total < result.minimum_noble_bonuses_) result.minimum_noble_bonuses_ = total;
    }
    result.payload_sha256_ =
        Sha256::hex(Sha256::digest(canonical_catalog(contract, result.cards_, result.nobles_)));
    result.contract_ = std::move(contract);
    return result;
}

void Catalog::throw_unknown_card() { throw std::out_of_range("unknown card id"); }

void Catalog::throw_unknown_noble() { throw std::out_of_range("unknown noble id"); }

void Catalog::throw_unknown_tier() { throw std::invalid_argument("tier must be 1, 2, or 3"); }

}  // namespace splendor
