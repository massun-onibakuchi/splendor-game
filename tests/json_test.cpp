#include "splendor/json.hpp"

#include <gtest/gtest.h>

#include <clocale>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

using splendor::Json;

// Logs and reports are stored as hosts wrote them: key order and exact integers survive.
TEST(JsonText, ValuesDumpAsParsed) {
    const std::string text =
        R"({"z":18446744073709551615,"a":-9223372036854775808,"m":[true,null,0.5,"\u00e9\n"]})";
    const Json value = Json::parse(text);
    EXPECT_EQ(value.at("z").as_uint("z"), UINT64_MAX);
    EXPECT_EQ(value.dump(), R"({"z":18446744073709551615,"a":-9223372036854775808,"m":[true,null,0.5,"é\n"]})");
    EXPECT_EQ(Json::parse(value.dump()), value);
}

// Untrusted logs and requests: anything but one well-formed value is rejected.
TEST(JsonText, MalformedTextIsRejected) {
    for (const char* text : {"", "{} {}", R"({"a":1,"a":2})", R"("\ud800")", "[1,]", "01", "nul"}) {
        EXPECT_THROW(static_cast<void>(Json::parse(text)), std::invalid_argument) << text;
    }
    // Nesting is bounded, so a hostile log cannot exhaust the stack.
    EXPECT_THROW(static_cast<void>(Json::parse(std::string(100'000, '[') + std::string(100'000, ']'))),
                 std::invalid_argument);
    EXPECT_NO_THROW(static_cast<void>(Json::parse(std::string(64, '[') + std::string(64, ']'))));
}

TEST(JsonText, CheckedReadsEnforceTheirContract) {
    const Json value = Json::parse(R"({"seat":4,"zero":0,"negative":-1,"half":1.5})");
    EXPECT_EQ(value.at("seat").as_uint("seat", 3), 4U);
    EXPECT_THROW(static_cast<void>(value.at("seat").as_uint("seat", 2)), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(value.at("zero").as_uint("zero", 8, true)), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(value.at("negative").as_uint("negative")), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(value.at("half").as_uint("half")), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(value.at("seat").as_string("seat")), std::invalid_argument);
    EXPECT_NO_THROW(static_cast<void>(value.closed({"half", "negative", "zero", "seat"}, "request")));
    EXPECT_THROW(static_cast<void>(value.closed({"seat", "zero", "negative"}, "request")), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(value.closed({"seat", "zero", "negative", "half", "extra"}, "request")),
                 std::invalid_argument);
}

// A host that sets a comma-decimal numeric locale still reads and writes JSON numbers.
TEST(JsonText, NumbersIgnoreTheProcessNumericLocale) {
    const std::string previous = std::setlocale(LC_NUMERIC, nullptr);
    if (!std::setlocale(LC_NUMERIC, "de_DE.UTF-8") && !std::setlocale(LC_NUMERIC, "fr_FR.UTF-8")) {
        GTEST_SKIP() << "no comma-decimal locale installed";
    }
    const Json value = Json::parse(R"({"c":0.75,"t":1.0})");
    const double c = value.at("c").as_double("c");
    const std::string dumped = value.dump();
    std::setlocale(LC_NUMERIC, previous.c_str());
    EXPECT_EQ(c, 0.75);
    EXPECT_EQ(dumped, R"({"c":0.75,"t":1.0})");
}

}  // namespace
