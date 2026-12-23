#pragma once

// Reads the JSON files a person writes for a whole project (`palette.h`, `paint_plan.h`): every
// problem is kept, so one message names them all.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "uzp_core/manifest/json.h"
#include "uzp_core/types/errors.h"

namespace uzp::python {

using Rgb = std::array<double, 3>;  ///< sRGB as stored, 0 to 1

struct PlanReader {
    std::filesystem::path folder;  ///< the files it names are relative to
    std::vector<std::string> problems;

    void Problem(const std::string& where, const std::string& what) { problems.push_back(where + ": " + what); }

    /// `ValueError` with `title` and every problem, when there is one.
    void Finish(const std::string& title) const {
        if (problems.empty()) return;
        std::string text = title;
        for (const std::string& problem : problems) text += "\n  " + problem;
        throw core::ValueError(text);
    }

    /// The member `key`, none when it is absent or null.
    static const core::json::Value* Member(const core::json::Object& object, const std::string& key) {
        const auto found = object.find(key);
        return found == object.end() || found->second.IsNull() ? nullptr : &found->second;
    }
    static double Real(const core::json::Value& value) {
        return value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : std::get<double>(value.data);
    }

    const core::json::Object* ObjectAt(const core::json::Value& value, const std::string& where,
                                       std::initializer_list<std::string_view> known) {
        if (!value.IsObject()) {
            Problem(where, "must be an object");
            return nullptr;
        }
        const core::json::Object& object = std::get<core::json::Object>(value.data);
        for (const auto& [key, ignored] : object) {
            if (known.size() != 0 && std::ranges::find(known, key) == known.end()) Problem(where, "unknown key '" + key + "'");
        }
        return &object;
    }

    std::optional<double> NumberAt(const core::json::Value& value, const std::string& where, int least, int greatest) {
        const double number = value.IsNumber() ? Real(value) : std::nan("");
        if (!(number >= least && number <= greatest)) {
            Problem(where, "must be a number from " + std::to_string(least) + " to " + std::to_string(greatest));
            return std::nullopt;
        }
        return number;
    }

    std::optional<Rgb> ColourAt(const core::json::Value& value, const std::string& where) {
        Rgb out{};
        if (value.IsString()) {
            const std::string& text = std::get<std::string>(value.data);
            const bool hex = text.size() == 7 && text[0] == '#' && std::all_of(text.begin() + 1, text.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
            if (hex) {
                for (std::size_t i = 0; i < 3; ++i) out[i] = std::stoi(text.substr(1 + 2 * i, 2), nullptr, 16) / 255.0;
                return out;
            }
        } else if (value.IsArray() && std::get<core::json::Array>(value.data).size() == 3) {
            const core::json::Array& codes = std::get<core::json::Array>(value.data);
            bool good = true;
            for (std::size_t i = 0; i < 3; ++i) {
                const double code = codes[i].IsNumber() ? Real(codes[i]) : -1.0;
                good = good && code >= 0.0 && code <= 255.0;
                out[i] = code / 255.0;
            }
            if (good) return out;
        }
        Problem(where, "a colour is \"#RRGGBB\" or three codes from 0 to 255");
        return std::nullopt;
    }
};

}  // namespace uzp::python
