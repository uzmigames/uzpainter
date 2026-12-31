#pragma once

// The project a `uzpainter_native` script works on, and the mutation contract of
// docs/architecture/10-python-api.md §5 (task phase1.19_pyapi-native-module).
//
// - One project at a time: a project store (`src/store/`) bound to a `core::Document`. A project
//   created from a mesh lives in a private folder of the temporary directory until `save_as` gives
//   it a path (`file_path()` is None meanwhile); closing it removes that folder.
// - One API call = one transaction: `Mutate` submits the call through the project store
//   (`ProjectStore::Submit`, `core::Execute`) with a fresh idempotency key and the current revision
//   as its precondition, runs the Phase 1 support check (`evaluator::RequireSupported`, decision
//   082) on the working copy, and returns the committed result or raises. A call that fails
//   commits nothing; another thread's commit in between raises `StaleRevisionError`.
// - The native `Transaction` (`OpenTransaction`) makes several calls of one thread atomic: each
//   call is applied to the transaction's working copy, reads on that thread see the working copy,
//   and the block commits once or not at all. Its calls are checked without the bitmaps' images,
//   and its final working copy with them, before it commits (`evaluator/support.h`, decision 240).
// - Thread rules of 02-runtime-topology.md §4: the document lock is held only while a call edits
//   the working copy (or for the duration of a native `Transaction`); the GIL is released around
//   every wait for the document lock, a job or the store, so other Python threads run meanwhile.
//
// Every function here may be called with or without the GIL; the bindings release it around
// `Mutate`, the lifecycle calls and job waits.

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "evaluator/admission.h"
#include "evaluator/profile.h"
#include "store/project_store.h"
#include "uzp_core/document/document.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/transaction/transaction.h"
#include "uzp_core/types/enums.h"
#include "uzp_core/types/ids.h"
#include "uzp_core/types/project.h"

namespace uzp::python {

/// UzPainter's version (`build.zig.zon`), reported by `application.version()`.
inline constexpr const char* kAppVersion = "0.1.0";

/// The result of one API call (QG-03). `status` is `committed` or `no_op`, or `pending` for a call
/// applied inside an open native `Transaction` (its `changes` are what the call changed in the
/// working copy; `revision` is the revision the transaction started from).
struct CallResult {
    std::string status;
    std::int64_t revision = 0;
    core::ChangeSet changes;
    core::json::Object returned;
};

/// What `project.create` takes (the reference program's `project.Settings`, the members UzPainter
/// reads).
struct CreateSettings {
    std::optional<core::NormalMapFormat> normal_map_format;
    std::optional<core::TangentSpace> tangent_space;
    std::optional<core::ProjectWorkflow> workflow;
    std::optional<int> default_texture_resolution;
    std::optional<double> mesh_unit_scale;
    std::optional<bool> import_cameras;
    /// The id of an installed project template (`assets/templates/<id>.json`); none = "default".
    std::optional<std::string> template_id;
    /// The SHA-256 of the OCIO configuration the project is created under; none = Legacy. Only
    /// the reference program's shipped config (`evaluator::kReferenceOcioConfigSha256`) is
    /// supported (decision 207).
    std::optional<std::string> ocio_config_hash;
    /// The evaluator profile the project records (`evaluator/profile.h`); none = the session's
    /// (`Session::SetNewProjectProfile`), which is `evaluator::kCurrentProfile` unless set.
    std::optional<std::string> evaluator_profile;
};

/// `NotYetSupported` for settings `Session::Create` refuses before reading the mesh: a workflow
/// other than Default, and an OCIO configuration other than the reference program's shipped config.
void CheckCreateSettings(const CreateSettings& settings);

/// What the typed MCP tool `project_create` adds to `Session::Create` (decision 164).
struct CreateCall {
    /// The request the creating transaction decides and records in the new project's first
    /// transaction: the client's key and original precondition; a fresh key when absent.
    std::optional<core::MutationRequest> request;
    /// Runs inside the creating transaction, after the texture sets are created.
    std::function<void(core::Edit&, store::ProjectStore&)> extra;
};

struct RevisionEvaluation;

/// The open project.
struct OpenProject {
    std::unique_ptr<store::ProjectStore> store;
    std::unique_ptr<core::Document> document;
    /// The private folder of a project that was never saved (empty once it has a path).
    std::filesystem::path untitled_dir;
    /// The mesh file the project was created from (`last_imported_mesh_path`).
    std::string mesh_path;
    /// The file the store reads and writes, as an absolute path resolved against the working
    /// directory when `open` or `save_as` ran: a bundle directory opens as the `.uzp` it was
    /// imported into, and this names that file. An export job names its project with it, and
    /// `project.absolute_file_path()` returns it, so a later change of directory or of project does
    /// not move it and reopening it reopens the project (decision 118). Empty while untitled. The
    /// mesh's source is the document's own `MeshReference::source`.
    std::filesystem::path project_source;
    /// The default `(texture set, stack)` address (`textureset.get/set_active_stack`).
    core::Id active_set = core::kNoId;
    core::Id active_stack = core::kNoId;
    /// The CPU evaluation of the revision an export, capture or diagnostic last read, kept for the
    /// next call on that revision, and whether a call holds it (evaluation.h). Guarded by
    /// `evaluation_mutex`.
    std::mutex evaluation_mutex;
    std::shared_ptr<RevisionEvaluation> evaluation;
    bool evaluation_leased = false;

    ~OpenProject();
};

/// The revision a script last committed and every committed call result, recorded while a
/// script runs (`script.h`).
struct ScriptLog {
    std::optional<std::int64_t> last_committed_revision;
    std::vector<CallResult> committed;
};

struct TextureAddress {
    core::Id set = core::kNoId, stack = core::kNoId;
    int tile_u = 0, tile_v = 0;
    core::ChannelType channel = core::ChannelType::BaseColor;
    bool operator==(const TextureAddress&) const = default;
};

struct TextureState {
    TextureAddress address;
    std::string digest;
    std::uint64_t cache_key = 0;
    std::vector<core::Id> dependencies;
};

struct TextureStateSnapshot {
    std::uint64_t generation = 0;
    std::int64_t revision = 0;
    std::vector<TextureState> textures;
    std::vector<std::string> errors;
};

struct TextureInvalidation {
    core::Id node = core::kNoId;
    std::optional<core::ChannelType> channel;
    bool operator==(const TextureInvalidation&) const = default;
};

struct TextureStateNotice {
    std::shared_ptr<const TextureStateSnapshot> snapshot;
    std::vector<TextureAddress> invalidated;
};

class Session {
public:
    static Session& Get();
    /// Worker startup pins its ready device's tile budget. No budget leaves CPU-only
    /// metadata operations available, including workers whose selected GPU is unavailable.
    void SetAdmissionLimits(std::optional<evaluator::AdmissionLimits> limits);
    /// The evaluator profile of the projects `Create` makes without one (`run --evaluator-profile`):
    /// a registered id, set before any script runs.
    void SetNewProjectProfile(std::string profile) { new_project_profile_ = std::move(profile); }

    // ── Lifecycle (`uzpainter_native.project`) ───────────────────────────────────────────────────────
    /// Imports the mesh and creates an untitled project with one texture set per material, in
    /// one transaction (`call`: its request and an extra edit); returns that transaction's result.
    /// `ProjectError` when a project is open; mesh refusals as `mesh::ImportError`; a refused or
    /// failed transaction raises as `Mutate` does, and no project is opened.
    core::TransactionResult Create(const std::filesystem::path& mesh_path, const CreateSettings& settings,
                                   const CreateCall& call = {});
    /// `ProjectError` when a project is open or the file cannot be opened. `untitled`: `path` is
    /// the store of an untitled project (`<untitled folder>/Untitled.uzp`) left by a worker that
    /// died; it is reopened as that untitled project (no file path, the folder removed on close),
    /// the worker's recovery (src/supervisor/worker.cpp).
    void Open(const std::filesystem::path& path, bool untitled = false);
    /// Rebuilds a recipe dump (`core::ProjectFromRecipe`) into a new untitled project in one
    /// transaction (03 §6, §7): every resource the dump stores is read from `resources_dir`, a file
    /// named `<sha256>` with any extension (the `export-bundle` `res/` layout) whose bytes must hash
    /// to it; the mesh must re-derive from the stored bytes alone; the support check runs on the
    /// whole project (a release gap raises `NotYetSupported` before anything is created).
    /// `ProjectError` when a project is open, a resource file is missing or holds other bytes.
    void Rebuild(const core::json::Value& dump, const std::filesystem::path& resources_dir);
    /// `ProjectError` when none is open, `BusyError` while a job runs.
    void Close();
    /// The reference program's close loses what was not saved (decision 244): a saved project whose
    /// current revision is not its last named checkpoint gets one revert to that checkpoint, saved,
    /// so the file reopens as it was saved with `needs_saving()` false; the dropped revisions stay
    /// in the history. The facade's `discard_unsaved` makes the same two calls. Nothing for an
    /// untitled project (closing removes it) or one without unsaved revisions. `ProjectError` when
    /// none is open, `BusyError` while a job runs.
    void DiscardUnsaved();
    bool IsOpen() const;
    /// `ProjectError` for an untitled project (it has no path yet).
    core::Checkpoints Save(store::SaveMode mode);
    core::Checkpoints SaveAs(const std::filesystem::path& path, store::SaveMode mode,
                            store::SaveTargetPolicy policy = store::SaveTargetPolicy::create_only);
    void SaveAsCopy(const std::filesystem::path& path);
    /// Appends a revision whose project is the one of `revision` (or the checkpoint `name`).
    CallResult Revert(std::optional<std::int64_t> revision, const std::string& checkpoint);
    /// The revert of the typed tool `project_revert`: `request` as its client sent it, decided
    /// against the stored operation rows; returns the decision and, when executed, the result
    /// (recorded like `Submit`'s).
    core::RequestOutcome RevertRequest(core::MutationRequest request, std::optional<std::int64_t> revision,
                                       const std::string& checkpoint);

    /// The open project (`ProjectError` when none). Holding it keeps the store and the document
    /// alive across a concurrent `Close`.
    std::shared_ptr<OpenProject> Current() const;
    /// The file path, or nullopt for an untitled project.
    std::optional<std::filesystem::path> FilePath() const;

    // ── Reads and mutations ───────────────────────────────────────────────────────────────────
    /// The project this thread reads: the working copy of its open native `Transaction`, or
    /// the current revision.
    std::shared_ptr<const core::Project> ReadProject() const;
    /// The project of `open` as this thread reads it: the working copy of its open native
    /// `Transaction` when that transaction is on `open` (`ProjectError` when it is on another
    /// open project), else `open`'s current revision. A caller
    /// that takes one `Current()` reads its project once through this, so every check of one call
    /// (resolution, observation lookup, UUID) sees the same open project and the same project.
    std::shared_ptr<const core::Project> ReadProjectOf(const std::shared_ptr<OpenProject>& open) const;
    std::int64_t Revision() const;

    /// One API call (see above). `tool` and `arguments` form the operation record's request.
    CallResult Mutate(const std::string& tool, core::json::Object arguments,
                      const std::function<void(core::Edit&)>& call);
    /// One typed tool call of the worker (src/supervisor/worker.cpp): `request` as its client sent
    /// it (its own idempotency key and original precondition), decided against the stored
    /// operation rows and executed only when admitted (`ProjectStore::Submit`), with the support
    /// check of `Mutate`. Returns the decision and, when executed, the committed or failed
    /// result; a committed result is recorded like `Mutate`'s. Not inside a native `Transaction`.
    core::RequestOutcome Submit(core::MutationRequest request, const std::function<void(core::Edit&)>& call);

    /// The native `Transaction` of this thread: opened (waiting for the document lock), then
    /// committed or rolled back. `Commit` runs the support check with the bitmaps' images on the
    /// final working copy, and raises the transaction's error when it fails.
    void OpenTransaction(const std::string& name);
    CallResult CommitTransaction();
    void RollbackTransaction();
    bool TransactionOpen() const;

    /// The result of this thread's last API call.
    std::optional<CallResult> LastResult() const;

    /// Starts and stops recording `ScriptLog` for this thread.
    void BeginScriptLog();
    ScriptLog EndScriptLog();

    /// The id of a running job, if any (`BusyError` checks).
    std::function<std::optional<std::string>()> running_job;

    /// Called after every change of what the session durably holds: a project created, opened,
    /// closed or saved under a new path, and every committed call. The worker reports the open
    /// project and its revision to its supervisor from here, before the call that caused the
    /// change returns (src/supervisor/worker.cpp). Set before any project is opened; called on
    /// the thread that made the change, outside the session's lock.
    std::function<void()> on_durable_change;

    std::shared_ptr<const TextureStateSnapshot> TextureSnapshot() const;
    std::uint64_t SubscribeTextures();
    void UnsubscribeTextures(std::uint64_t token);
    void WakeTextures(std::uint64_t token);
    std::vector<TextureStateNotice> DrainTextures(std::uint64_t token, double timeout);

private:
    Session() = default;
    void RequireNotBusy(const std::string& what) const;
    void Record(const CallResult& result, const std::vector<TextureInvalidation>& invalidated = {},
                const std::shared_ptr<OpenProject>& origin = {});
    void NotifyDurableChange(const std::vector<TextureInvalidation>& invalidated = {}) const;
    void PublishTextures(const std::vector<TextureInvalidation>& invalidated,
                         const std::shared_ptr<OpenProject>& origin) const;
    void SetCurrent(std::shared_ptr<OpenProject> project);
    void RequireAdmission(const core::Project& project) const;

    mutable std::mutex admission_mutex_;
    std::optional<evaluator::AdmissionLimits> admission_limits_;
    std::string new_project_profile_{evaluator::kCurrentProfile};

    mutable std::mutex mutex_;  // guards current_
    std::shared_ptr<OpenProject> current_;
    std::uint64_t generation_ = 0;  // guarded by mutex_
    struct TextureSubscriber {
        std::deque<TextureStateNotice> pending;
        bool wake = false;
        bool overflow = false;
        std::uint64_t generation = 0;
        std::int64_t revision = 0;
    };
    mutable std::mutex texture_mutex_;
    mutable std::condition_variable texture_changed_;
    mutable std::map<std::uint64_t, TextureSubscriber> texture_subscribers_;
    std::uint64_t next_texture_subscriber_ = 0;
};

/// A UTF-8 path as a filesystem path, and a filesystem path as UTF-8 with `/` separators.
std::filesystem::path PathFromUtf8(std::string_view text);
std::string Utf8(const std::filesystem::path& path);

/// A fresh idempotency key (`py-<random 128-bit hex>`).
std::string NewKey();
/// The current UTC time in RFC 3339 (`2026-10-12T09:30:00Z`).
std::string NowUtc();

}  // namespace uzp::python
