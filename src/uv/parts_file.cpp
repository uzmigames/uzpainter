#include <algorithm>
#include <cmath>
#include <limits>

#include "uv/unwrap.h"

namespace uzp::uv {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

[[noreturn]] void Refuse(const std::string& where, const std::string& what) {
    throw UvError("parts file: " + where + " " + what);
}

template <typename T>
const T& As(const Value& value, const std::string& where, const char* kind) {
    const T* out = std::get_if<T>(&value.data);
    if (out == nullptr) Refuse(where, std::string("must be ") + kind);
    return *out;
}

double Number(const Value& value, const std::string& where, double low, double high) {
    if (!value.IsNumber()) Refuse(where, "must be a number");
    const double out = value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : std::get<double>(value.data);
    if (out < low || out > high) {
        Refuse(where, "must be from " + core::json::FormatDouble(low) + " to " + core::json::FormatDouble(high));
    }
    return out;
}

int Whole(const Value& value, const std::string& where, int low, int high) {
    const std::int64_t out = As<std::int64_t>(value, where, "a whole number");
    if (out < low || out > high) Refuse(where, "must be from " + std::to_string(low) + " to " + std::to_string(high));
    return static_cast<int>(out);
}

Vec3 Direction(const Value& value, const std::string& where) {
    const Array& list = As<Array>(value, where, "a direction [x, y, z]");
    if (list.size() != 3) Refuse(where, "must be a direction [x, y, z]");
    std::array<double, 3> v{};
    for (std::size_t i = 0; i < 3; ++i) v[i] = Number(list[i], where, -1e9, 1e9);
    const Vec3 out{v[0], v[1], v[2]};
    if (!(Length(out) > 0.0)) Refuse(where, "is zero");
    return out * (1.0 / Length(out));
}

std::vector<std::pair<std::int32_t, std::int32_t>> Edges(const Value& value, const std::string& where) {
    std::vector<std::pair<std::int32_t, std::int32_t>> out;
    for (const Value& pair : As<Array>(value, where, "a list of position pairs")) {
        const Array& ends = As<Array>(pair, where, "a list of position pairs");
        if (ends.size() != 2) Refuse(where, "must be a list of position pairs");
        constexpr int kMost = std::numeric_limits<int>::max();
        out.emplace_back(Whole(ends[0], where, 0, kMost), Whole(ends[1], where, 0, kMost));
    }
    return out;
}

PartSpec Part(const Value& value, const std::string& where) {
    PartSpec out;
    if (value.IsString()) {
        out.name = std::get<std::string>(value.data);
        return out;
    }
    for (const auto& [key, v] : As<Object>(value, where, "a name or an object")) {
        const std::string at = where + "." + key;
        if (key == "name") {
            out.name = As<std::string>(v, at, "a text");
        } else if (key == "material") {
            out.material = As<std::string>(v, at, "a text");
        } else if (key == "density") {
            out.density = Number(v, at, 0.01, 100.0);
        } else if (key == "cuts") {
            out.cuts = Whole(v, at, 0, 64);
        } else if (key == "up") {
            out.up = Direction(v, at);
        } else if (key == "seen_from") {
            out.seen_from = Direction(v, at);
        } else if (key == "open_borders") {
            out.open_borders = Whole(v, at, 0, 1000);
        } else {
            Refuse(at, "is not known");
        }
    }
    if (out.name.empty()) Refuse(where, "has no name");
    return out;
}

}  // namespace

PartsFile ReadPartsFile(std::string_view text) {
    Value root;
    try {
        root = core::json::Parse(text);
    } catch (const core::json::ParseError& e) {
        throw UvError("parts file: byte " + std::to_string(e.offset()) + ": " + e.what());
    }
    PartsFile out;
    bool schema = false;
    for (const auto& [key, v] : As<Object>(root, "the file", "a JSON object")) {
        if (key == "schema") {
            schema = As<std::string>(v, key, "a text") == "uzpainter/uv-parts/1";
        } else if (key == "parts") {
            const Array& list = As<Array>(v, key, "a list");
            for (std::size_t i = 0; i < list.size(); ++i) out.parts.push_back(Part(list[i], "parts[" + std::to_string(i) + "]"));
        } else if (key == "face_part") {
            const Array& list = As<Array>(v, key, "a list");
            out.face_part.reserve(list.size());
            for (const Value& part : list) out.face_part.push_back(Whole(part, key, 0, std::numeric_limits<int>::max()));
        } else if (key == "seams") {
            out.seams = Edges(v, key);
        } else if (key == "not_seams") {
            out.not_seams = Edges(v, key);
        } else if (key == "up") {
            out.up = Direction(v, key);
        } else if (key == "seen_from") {
            out.seen_from = Direction(v, key);
        } else if (key == "sheet") {
            out.pack.sheet = Whole(v, key, 64, 16384);
        } else if (key == "gap_px") {
            out.pack.gap = Number(v, key, 0.0, 1024.0);
        } else if (key == "border_px") {
            out.pack.border = Number(v, key, 0.0, 1024.0);
        } else if (key == "stretch") {
            out.stretch = Number(v, key, 1.0, 100.0);
        } else if (key == "limits") {
            for (const auto& [limit, value] : As<Object>(v, key, "an object")) {
                if (limit == "stretch_p90") {
                    out.limits.stretch_p90 = Number(value, "limits.stretch_p90", 1.0, 1e9);
                } else if (limit == "over_2") {
                    out.limits.over_two = Number(value, "limits.over_2", 0.0, 1.0);
                } else if (limit == "used") {
                    out.limits.used = Number(value, "limits.used", 0.0, 1.0);
                } else {
                    Refuse("limits." + limit, "is not known");
                }
            }
        } else {
            Refuse(key, "is not known");
        }
    }
    if (!schema) Refuse("schema", "must be \"uzpainter/uv-parts/1\"");
    if (out.parts.empty()) Refuse("parts", "is missing or empty");
    if (out.face_part.empty()) Refuse("face_part", "is missing or empty");
    std::vector<char> used(out.parts.size());
    for (const std::int32_t part : out.face_part) {
        if (static_cast<std::size_t>(part) >= used.size()) Refuse("face_part", "names part " + std::to_string(part) + " of " + std::to_string(used.size()));
        used[static_cast<std::size_t>(part)] = 1;
    }
    std::vector<std::string> names;
    for (std::size_t p = 0; p < used.size(); ++p) {
        if (!used[p]) Refuse("part '" + out.parts[p].name + "'", "has no face");
        names.push_back(out.parts[p].name);
    }
    std::sort(names.begin(), names.end());
    if (const auto twin = std::adjacent_find(names.begin(), names.end()); twin != names.end()) Refuse("part '" + *twin + "'", "is listed twice");
    return out;
}

}  // namespace uzp::uv
