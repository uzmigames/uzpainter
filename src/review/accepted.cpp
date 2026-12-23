#include "review/accepted.h"

#include <charconv>
#include <string_view>

#include "uzp_core/types/errors.h"

namespace uzp::review {

namespace {

using core::json::Array;
using core::json::Object;
using core::json::Value;

const Object& ObjectOf(const Value& value, const std::string& where) {
    if (!value.IsObject()) throw core::ValueError(where + " is an object");
    return std::get<Object>(value.data);
}

double NumberOf(const Value& value) {
    return value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : std::get<double>(value.data);
}

/// The value at `path` of a region, its keys and indices separated by dots.
const Value* At(const Value& region, std::string_view path) {
    const Value* at = &region;
    while (at != nullptr && !path.empty()) {
        const std::size_t dot = path.find('.');
        const std::string_view key = path.substr(0, dot);
        path = dot == std::string_view::npos ? std::string_view() : path.substr(dot + 1);
        if (at->IsObject()) {
            const Object& object = std::get<Object>(at->data);
            const auto found = object.find(key);
            at = found == object.end() ? nullptr : &found->second;
        } else if (at->IsArray()) {
            const Array& array = std::get<Array>(at->data);
            std::size_t index = array.size();
            const auto [end, error] = std::from_chars(key.data(), key.data() + key.size(), index);
            at = error == std::errc{} && end == key.data() + key.size() && index < array.size() ? &array[index] : nullptr;
        } else {
            at = nullptr;
        }
    }
    return at;
}

}  // namespace

Accepted ParseAccepted(const Value& document) {
    const Object& given = ObjectOf(document, "the accepted ranges");
    const auto schema = given.find("schema");
    if (schema == given.end() || schema->second != Value("uzpainter/paint-ranges/1")) {
        throw core::ValueError("the accepted ranges need \"schema\": \"uzpainter/paint-ranges/1\"");
    }
    Accepted out;
    for (const auto& [key, value] : given) {
        if (key == "schema" || key == "comment") continue;
        if (key == "regions") {
            for (const auto& [region, material] : ObjectOf(value, "'regions'")) {
                if (!material.IsString()) throw core::ValueError("regions: '" + region + "' names its material");
                out.materials[region] = std::get<std::string>(material.data);
            }
        } else if (key == "materials") {
            for (const auto& [material, ranges] : ObjectOf(value, "'materials'")) {
                for (const auto& [what, range] : ObjectOf(ranges, "materials: '" + material + "'")) {
                    const Array* pair = range.IsArray() ? &std::get<Array>(range.data) : nullptr;
                    if (pair == nullptr || pair->size() != 2 || !(*pair)[0].IsNumber() || !(*pair)[1].IsNumber() || NumberOf((*pair)[0]) > NumberOf((*pair)[1])) {
                        throw core::ValueError("materials: '" + material + "': '" + what + "' is [least, most]");
                    }
                    out.ranges[material][what] = {NumberOf((*pair)[0]), NumberOf((*pair)[1])};
                }
            }
        } else {
            throw core::ValueError("the accepted ranges have no '" + key + "'");
        }
    }
    for (const auto& [region, material] : out.materials) {
        if (!out.ranges.contains(material)) throw core::ValueError("regions: '" + region + "': no material '" + material + "'");
    }
    return out;
}

Array OutsideOf(const Array& measured, const Accepted& accepted) {
    Array out;
    for (const Value& region : measured) {
        const std::string& name = std::get<std::string>(At(region, "name")->data);
        const auto material = accepted.materials.find(name);
        const auto ranges = accepted.ranges.find(material == accepted.materials.end() ? name : material->second);
        if (ranges == accepted.ranges.end()) continue;
        for (const auto& [what, range] : ranges->second) {
            const Value* value = At(region, what);
            const bool number = value != nullptr && value->IsNumber();
            if (number && NumberOf(*value) >= range[0] && NumberOf(*value) <= range[1]) continue;
            out.push_back(Object{{"region", name}, {"what", what}, {"value", number ? *value : Value()}, {"accepted", Array{range[0], range[1]}}});
        }
    }
    return out;
}

}  // namespace uzp::review
