#pragma once

// Strict reading of a plan: every refusal names the place in the file, and a name nobody asked for is refused.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "surface/merge_plan.h"
#include "uzp_core/manifest/json.h"

namespace uzp::detail {

using surface::PlanFile;

[[noreturn]] void Refuse(const std::string& where, const std::string& why);

/// JSON text; `what` names it in a refusal.
core::json::Value ParseText(std::string_view text, const std::string& what);

/// The bytes of a file, which must be those of its SHA-256.
std::string ReadChecked(const PlanFile& file);

/// An object of the plan and its place in it. `Done` refuses the names nobody asked for.
class Reader {
public:
    Reader(const core::json::Value& value, std::string where);

    [[nodiscard]] std::string At(std::string_view key) const;
    /// None when it is not there or null.
    const core::json::Value* Find(std::string_view key);
    const core::json::Value& Need(std::string_view key);

    std::string Text(std::string_view key);
    std::optional<std::string> TextIf(std::string_view key);
    /// Letters without accents, digits, `_` and `-`: it becomes part of the name of a file.
    std::string FileWord(std::string_view key);
    double Number(std::string_view key, double low, double high);
    bool Flag(std::string_view key);
    /// One of `words`: its index.
    std::size_t Word(std::string_view key, const std::vector<std::string>& words);
    /// {"file": ..., "sha256": ...} under `key`, relative to `folder`.
    PlanFile File(std::string_view key, const std::filesystem::path& folder);
    /// The same two names in this object itself.
    PlanFile Own(const std::filesystem::path& folder);

    void Done() const;
    [[nodiscard]] const core::json::Object& object() const { return *object_; }

private:
    const core::json::Object* object_ = nullptr;
    std::string where_;
    std::set<std::string, std::less<>> read_;
};

}  // namespace uzp::detail
