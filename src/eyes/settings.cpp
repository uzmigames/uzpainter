#include "eyes/settings.h"

#include <algorithm>
#include <array>
#include <optional>
#include <type_traits>
#include <variant>

namespace uzp::eyes {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

constexpr const char* kSchema = "uz/eye/1";
constexpr std::array<const char*, 3> kPupils{"round", "level", "slit"};

struct Number {
    const char* name;
    double Settings::* at;
    double low, high;
};
constexpr Number kNumbers[] = {
    {"share", &Settings::share, 0.3, 0.8},
    {"iris", &Settings::iris, 0.2, 0.95},
    {"reach", &Settings::reach, 80, 120},
    {"open", &Settings::open, 0.3, 1.5},
    {"ragged", &Settings::ragged, 0, 0.1},
    {"ruff", &Settings::ruff, 0, 0.15},
    {"inner_width", &Settings::inner_width, 0, 1},
    {"strands", &Settings::strands, 0.1, 4},
    {"thick", &Settings::thick, 0.2, 4},
    {"wander", &Settings::wander, 0, 3},
    {"contrast", &Settings::contrast, 0, 3},
    {"tissue", &Settings::tissue, 0, 1},
    {"collar", &Settings::collar, 0.02, 0.8},
    {"wreath", &Settings::wreath, 0, 2},
    {"furrows", &Settings::furrows, 0, 2},
    {"net", &Settings::net, 0, 1},
    {"mottle", &Settings::mottle, 0, 1},
    {"rim_width", &Settings::rim_width, 0, 0.5},
    {"blood", &Settings::blood, 0, 1},
    {"vein_width", &Settings::vein_width, 0.2, 4},
    {"age", &Settings::age, 0, 1},
    {"glow", &Settings::glow, 0, 1},
};

struct Whole {
    const char* name;
    std::int64_t Settings::* at;
    std::int64_t low, high;
};
constexpr Whole kWholes[] = {
    {"seed", &Settings::seed, 0, 4294967295}, {"granules", &Settings::granules, 0, 400},
    {"crypts", &Settings::crypts, 0, 80},     {"slits", &Settings::slits, 0, 400},
    {"flecks", &Settings::flecks, 0, 100},    {"trunks", &Settings::trunks, 0, 40},
    {"veins", &Settings::veins, 0, 200},      {"capillaries", &Settings::capillaries, 0, 5000},
};

struct Colour {
    const char* name;
    Rgb Settings::* at;
    std::array<int, 3> usual;  ///< 0 to 255
};
constexpr Colour kColours[] = {
    {"deep", &Settings::deep, {60, 34, 18}},      {"mid", &Settings::mid, {140, 90, 45}},     {"light", &Settings::light, {214, 170, 104}},
    {"inner", &Settings::inner, {150, 84, 34}},   {"rim", &Settings::rim, {30, 18, 14}},      {"hole", &Settings::hole, {5, 4, 4}},
    {"white", &Settings::white, {206, 192, 172}}, {"corner", &Settings::corner, {176, 118, 100}}, {"fresh", &Settings::fresh, {178, 34, 28}},
    {"old", &Settings::old, {104, 24, 44}},       {"faded", &Settings::faded, {196, 112, 92}},
};

[[noreturn]] void Refuse(std::string_view name, const std::string& why) { throw EyeError(std::string(name) + " " + why); }

std::string Text(std::string_view name, const Value& value) {
    const auto* text = std::get_if<std::string>(&value.data);
    if (text == nullptr) Refuse(name, "must be a text");
    return *text;
}

Rgb ColourOf(std::string_view name, const Value& value) {
    const auto* list = std::get_if<Array>(&value.data);
    std::array<double, 3> out{};
    bool good = list != nullptr && list->size() == 3;
    for (std::size_t c = 0; good && c < 3; ++c) {
        const auto* number = std::get_if<std::int64_t>(&(*list)[c].data);
        good = number != nullptr && *number >= 0 && *number <= 255;
        if (good) out[c] = static_cast<double>(*number) / 255.0;
    }
    if (!good) Refuse(name, "must be [red, green, blue], whole numbers from 0 to 255");
    return {out[0], out[1], out[2]};
}

/// Sets one setting; false for a name that is none.
bool Set(Settings& settings, std::string_view name, const Value& value) {
    for (const Number& known : kNumbers) {
        if (name != known.name) continue;
        const double number = value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : value.IsDouble() ? std::get<double>(value.data) : known.low - 1;
        if (!(number >= known.low && number <= known.high)) {
            Refuse(name, "must be a number from " + core::json::WriteCanonical(known.low) + " to " + core::json::WriteCanonical(known.high));
        }
        settings.*known.at = number;
        return true;
    }
    for (const Whole& known : kWholes) {
        if (name != known.name) continue;
        const auto* number = std::get_if<std::int64_t>(&value.data);
        if (number == nullptr || *number < known.low || *number > known.high) {
            Refuse(name, "must be a whole number from " + std::to_string(known.low) + " to " + std::to_string(known.high));
        }
        settings.*known.at = *number;
        return true;
    }
    for (const Colour& known : kColours) {
        if (name != known.name) continue;
        settings.*known.at = ColourOf(name, value);
        return true;
    }
    if (name == "pupil") {
        const auto* found = std::ranges::find(kPupils, Text(name, value));
        if (found == kPupils.end()) Refuse(name, "is '" + Text(name, value) + "' and can be round, level, slit");
        settings.pupil = static_cast<Pupil>(found - kPupils.begin());
        return true;
    }
    if (name == "name") {
        settings.name = Text(name, value);
        const bool plain = std::ranges::all_of(settings.name, [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-';
        });
        if (!plain || settings.name.empty()) Refuse(name, "names files, so it is of letters without accents, digits, _ and -");
        return true;
    }
    return false;
}

}  // namespace

Settings ReadSettings(std::string_view text) {
    const Value root = core::json::Parse(text);
    const auto* given = std::get_if<Object>(&root.data);
    if (given == nullptr) throw EyeError("the settings must be a JSON object");
    const auto schema = given->find("schema");
    if (schema == given->end()) Refuse("schema", "is missing");
    if (Text("schema", schema->second) != kSchema) Refuse("schema", "is '" + Text("schema", schema->second) + "' and must be " + kSchema);

    Settings settings;
    for (const Colour& known : kColours) settings.*known.at = {known.usual[0] / 255.0, known.usual[1] / 255.0, known.usual[2] / 255.0};
    for (const auto& [name, value] : *given) {
        if (name != "schema" && !Set(settings, name, value)) Refuse(name, "is not known");
    }
    if (settings.name.empty()) Refuse("name", "is missing");
    return settings;
}

Object Described(const Settings& settings) {
    Object out{{"pupil", kPupils[static_cast<std::size_t>(settings.pupil)]}};
    for (const Number& known : kNumbers) out[known.name] = settings.*known.at;
    for (const Whole& known : kWholes) out[known.name] = settings.*known.at;
    for (const Colour& known : kColours) {
        const Rgb colour = settings.*known.at;
        const auto whole = [](double v) { return static_cast<std::int64_t>(std::floor(v * 255.0 + 0.5)); };
        out[known.name] = Array{whole(colour.r), whole(colour.g), whole(colour.b)};
    }
    return out;
}

}  // namespace uzp::eyes
