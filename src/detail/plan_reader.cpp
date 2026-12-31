#include "detail/plan_reader.h"

#include <algorithm>
#include <utility>

#include "surface/surface.h"
#include "uv/files.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::detail {

using core::json::Value;

void Refuse(const std::string& where, const std::string& why) { throw surface::SurfaceError(where + " " + why); }

Value ParseText(std::string_view text, const std::string& what) {
    try {
        return core::json::Parse(text);
    } catch (const core::json::ParseError& e) {
        Refuse(what, "is not JSON: byte " + std::to_string(e.offset()) + ": " + e.what());
    }
}

std::string ReadChecked(const PlanFile& file) {
    std::string bytes = uv::ReadFile(file.path);
    if (const std::string is = core::Sha256Hex(bytes); is != file.sha256) {
        Refuse(file.name, "is not the file the plan was made for: its SHA-256 is " + is + ", and " + file.sha256 + " was expected");
    }
    return bytes;
}

Reader::Reader(const Value& value, std::string where) : where_(std::move(where)) {
    object_ = std::get_if<core::json::Object>(&value.data);
    if (object_ == nullptr) Refuse(where_.empty() ? "the plan" : where_, "must be a JSON object");
}

std::string Reader::At(std::string_view key) const { return where_.empty() ? std::string(key) : where_ + "." + std::string(key); }

const Value* Reader::Find(std::string_view key) {
    const auto found = object_->find(key);
    if (found == object_->end()) return nullptr;
    read_.insert(found->first);
    return found->second.IsNull() ? nullptr : &found->second;
}

const Value& Reader::Need(std::string_view key) {
    const Value* found = Find(key);
    if (found == nullptr) Refuse(At(key), "is missing");
    return *found;
}

std::string Reader::Text(std::string_view key) {
    const auto* text = std::get_if<std::string>(&Need(key).data);
    if (text == nullptr || text->empty()) Refuse(At(key), "must be a text");
    return *text;
}

std::optional<std::string> Reader::TextIf(std::string_view key) { return Find(key) == nullptr ? std::nullopt : std::optional(Text(key)); }

std::string Reader::FileWord(std::string_view key) {
    std::string text = Text(key);
    const bool plain = std::ranges::all_of(text, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-';
    });
    if (!plain) Refuse(At(key), "names files, so it is of letters without accents, digits, _ and -");
    return text;
}

double Reader::Number(std::string_view key, double low, double high) {
    const Value& value = Need(key);
    const double number = value.IsInt() ? static_cast<double>(std::get<std::int64_t>(value.data)) : value.IsDouble() ? std::get<double>(value.data) : low - 1.0;
    if (!(number >= low && number <= high)) Refuse(At(key), "must be a number from " + core::json::FormatDouble(low) + " to " + core::json::FormatDouble(high));
    return number;
}

bool Reader::Flag(std::string_view key) {
    const Value& value = Need(key);
    if (!value.IsBool()) Refuse(At(key), "must be true or false");
    return std::get<bool>(value.data);
}

std::size_t Reader::Word(std::string_view key, const std::vector<std::string>& words) {
    const std::string text = Text(key);
    const auto found = std::ranges::find(words, text);
    if (found == words.end()) {
        std::string known;
        for (const std::string& word : words) known += (known.empty() ? "" : ", ") + word;
        Refuse(At(key), "is '" + text + "' and can be " + known);
    }
    return static_cast<std::size_t>(found - words.begin());
}

PlanFile Reader::Own(const std::filesystem::path& folder) {
    PlanFile out;
    out.name = Text("file");
    out.path = folder / uv::FromUtf8(out.name);
    out.sha256 = Text("sha256");
    if (!core::IsSha256Hex(out.sha256)) Refuse(At("sha256"), "must be the 64 small hexadecimal digits of a SHA-256");
    return out;
}

PlanFile Reader::File(std::string_view key, const std::filesystem::path& folder) {
    Reader in(Need(key), At(key));
    PlanFile out = in.Own(folder);
    in.Done();
    return out;
}

void Reader::Done() const {
    for (const auto& [key, value] : *object_) {
        if (!read_.contains(key)) Refuse(At(key), "is not known");
    }
}

}  // namespace uzp::detail
