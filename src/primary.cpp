#include "splendor/choice.hpp"

#include <algorithm>

#include <array>
#include <charconv>
#include <cstring>
#include <stdexcept>

namespace splendor {
namespace {

// The source zone a family's key names.
std::string_view zone_name(const PrimaryFamily family) {
    switch (family) {
        case PrimaryFamily::ReserveVisible:
        case PrimaryFamily::BuyVisible: return "market";
        case PrimaryFamily::ReserveBlind: return "deck";
        case PrimaryFamily::BuyReserved: return "self_reserve";
        case PrimaryFamily::Take:
        case PrimaryFamily::PassForced: return "none";
    }
    return {};
}

// Formats one key on the stack, so a key costs one append. The capacity holds the
// longest key any primary's field values can spell.
class KeyWriter {
public:
    void text(const std::string_view value) {
        std::memcpy(end_, value.data(), value.size());
        end_ += value.size();
    }

    void number(const int value) {
        if (value >= 0 && value < 10) {
            *end_++ = static_cast<char>('0' + value);
            return;
        }
        end_ = std::to_chars(end_, buffer_.data() + buffer_.size(), value).ptr;
    }

    template <typename T, std::size_t N>
    void numbers(const std::array<T, N>& values) {
        for (std::size_t index = 0; index < values.size(); ++index) {
            if (index != 0) *end_++ = ',';
            number(static_cast<int>(values[index]));
        }
    }

    template <typename T>
    void field(const std::string_view label, const std::optional<T>& value) {
        if (!value) return;
        text(label);
        number(static_cast<int>(*value));
    }

    void primary(const Primary& value) {
        text(primary_family_name(value.family));
        text("|d=");
        numbers(value.token_delta);
        text("|p=");
        numbers(value.payment);
        text("|z=");
        text(zone_name(value.family));
        field("|t=", value.source_tier);
        field("|s=", value.source_slot);
        field("|o=", value.reserve_owner);
        field("|r=", value.reserve_slot);
        field("|c=", value.target_card_id);
    }

    std::string_view choice(const TurnChoice value) {
        if (value.is_main()) {
            text("main|");
            primary(value.primary());
        } else {
            text("cleanup|d=");
            numbers(value.returned());
            text("|n=");
            if (const auto slot = value.noble_slot()) number(*slot);
            else text("-");
        }
        return view();
    }

    std::string_view view() const {
        return {buffer_.data(), static_cast<std::size_t>(end_ - buffer_.data())};
    }

private:
    std::array<char, 160> buffer_;
    char* end_ = buffer_.data();
};

}  // namespace

std::string_view primary_family_name(const PrimaryFamily family) {
    switch (family) {
        case PrimaryFamily::Take: return "take";
        case PrimaryFamily::ReserveVisible: return "reserve_visible";
        case PrimaryFamily::ReserveBlind: return "reserve_blind";
        case PrimaryFamily::BuyVisible: return "buy_visible";
        case PrimaryFamily::BuyReserved: return "buy_reserved";
        case PrimaryFamily::PassForced: return "pass_forced";
    }
    return {};
}

std::string_view decision_phase_name(const DecisionPhase phase) {
    return phase == DecisionPhase::Main ? "main" : "cleanup";
}

void detail::append_primary_key(std::string& output, const Primary& primary) {
    KeyWriter key;
    key.primary(primary);
    output += key.view();
}

void detail::append_choice_key(std::string& output, const TurnChoice& choice) {
    output += KeyWriter{}.choice(choice);
}

std::string choice_key(const TurnChoice& choice) {
    return std::string(KeyWriter{}.choice(choice));
}

const TurnChoice& find_choice(const std::vector<TurnChoice>& choices, const std::string_view action_key) {
    const auto found = std::partition_point(choices.begin(), choices.end(), [&](const TurnChoice choice) {
        return KeyWriter{}.choice(choice) < action_key;
    });
    if (found == choices.end() || KeyWriter{}.choice(*found) != action_key) {
        throw std::invalid_argument("action key is not a legal choice of this decision: " + std::string(action_key));
    }
    return *found;
}

}  // namespace splendor
