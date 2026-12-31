// Native tests of the project store (`src/store/`; tasks phase1.4_store-container-operations and
// phase1.5_store-planes).
// Built by `zig build uzp-store-tests` with the test-only fault hooks (`src/store/fault.h`) and
// driven by tests/store/test_store.py.
//
// Usage:
//   uzp-store-tests run [case]              run every native case (or one); exit 0 when all pass
//   uzp-store-tests child <fault> <file>    open <file>, arm <fault> (kill-during-commit,
//                                           kill-after-commit or kill-in-plane-commit) and submit
//                                           one mutation; the hook terminates the process with
//                                           exit code 77
// Cases that need an interrupted process start this executable again as a child.

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "store/blobs.h"
#include "store/commit.h"
#include "store/container.h"
#include "store/fault.h"
#include "store/filter_observations.h"
#include "store/observation_inventory.h"
#include "store/integrity.h"
#include "store/planes.h"
#include "store/project_store.h"
#include "store/versioning.h"
#include "uzp_core/document/document.h"
#include "uzp_core/document/nodes.h"
#include "uzp_core/manifest/json.h"
#include "uzp_core/manifest/manifest.h"
#include "uzp_core/manifest/sha256.h"
#include "uzp_core/transaction/transaction.h"
#include "uzp_core/types/errors.h"
#include "../filter_observation_v2_fixture.h"
#include "../no_error_dialogs.h"
#include "../posix_child.h"

namespace {

using namespace uzp::core;
using namespace uzp::store;
namespace fs = std::filesystem;

struct Failure {
    std::string message;
};

#define CHECK(cond)                                                                                     \
    do {                                                                                                \
        if (!(cond)) throw Failure{std::string(__FILE__ ":") + std::to_string(__LINE__) + ": " #cond}; \
    } while (false)

template <typename E, typename F>
E ExpectThrow(F&& body, const char* what) {
    try {
        body();
    } catch (const E& error) {
        return error;
    }
    throw Failure{std::string("expected an exception: ") + what};
}

#define EXPECT_THROW(E, expr) ExpectThrow<E>([&] { expr; }, #expr)

bool Contains(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

constexpr const char* kUuid = "6f1c2a3e-0000-4000-8000-0000000000aa";
constexpr Id kSet = 1, kStack = 3;
const InsertPosition kTop = InsertPosition::FromStack(kSet, kStack);

Project BaseProject() {
    Project p;
    p.versions.app_version = "0.0.0";
    p.versions.evaluator_profile = "painter-12.1-isolated-linear";
    TextureSet set;
    set.id = p.AllocateId();
    set.name = "M_body";
    set.original_name = "M_body";
    set.material_id = "material-0";
    set.uv_tiles = {UVTile{p.AllocateId(), 1001, {}}};
    Stack stack;
    stack.id = p.AllocateId();
    stack.channels[ChannelType::BaseColor] = Channel{ChannelFormat::sRGB8, "", {}};
    set.stacks = {stack};
    p.texture_sets = {set};
    return p;
}

DocumentState NewState(Project project = BaseProject()) {
    DocumentState state;
    state.project_uuid = kUuid;
    state.project = std::move(project);
    return state;
}

MutationRequest Req(const std::string& key, std::optional<std::int64_t> expected, std::string name = "") {
    return MutationRequest{"layer_insert", json::Object{{"name", name.empty() ? key : name}}, key, expected};
}

/// A working directory per case under the system temp folder, emptied first.
fs::path WorkDir(const std::string& name) {
    const fs::path dir = fs::temp_directory_path() /
                         ("uzp-store-tests-" + std::to_string(GetCurrentProcessId())) / name;
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

std::string ReadBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream bytes;
    bytes << file.rdbuf();
    return bytes.str();
}

void WriteBytes(const fs::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

/// Incompressible bytes (xorshift).
std::string Noise(std::size_t size, std::uint64_t seed) {
    std::string bytes(size, '\0');
    std::uint64_t x = seed;
    for (char& c : bytes) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        c = static_cast<char>(x & 0xff);
    }
    return bytes;
}

ResourceMeta Meta(Id id, std::string name, std::size_t size) {
    ResourceMeta meta;
    meta.id = id;
    meta.name = std::move(name);
    meta.mime = "image/png";
    meta.size = static_cast<std::int64_t>(size);
    meta.usage = "TEXTURE";
    meta.origin = "import";
    meta.imported_at = "2026-10-10T00:00:00Z";
    meta.color_space = "sRGB";
    return meta;
}

/// A store and the document attached to it (the document is destroyed first).
struct Session {
    std::unique_ptr<ProjectStore> store;
    std::unique_ptr<Document> doc;
    IntegrityReport report;
    bool migrated = false;
};

Session OpenSession(const fs::path& path, const OpenOptions& options = {}) {
    ProjectStore::Opened opened = ProjectStore::Open(path, options);
    Session s{std::move(opened.store), std::make_unique<Document>(std::move(opened.state)), opened.report,
              opened.migrated};
    s.store->Attach(*s.doc);
    return s;
}

fs::path CreateProject(const fs::path& dir, CreateOptions options = {}, Project project = BaseProject()) {
    const fs::path path = dir / "project.uzp";
    ProjectStore::Create(path, NewState(std::move(project)), options);
    return path;
}

/// Inserts a fill layer named after the key.
RequestOutcome AddLayer(Session& s, const std::string& key, std::optional<std::int64_t> expected,
                        const std::string& name = "") {
    return s.store->Submit(*s.doc, Req(key, expected, name),
                           [&](Edit& e) { e.Insert(kTop, NodeType::FillLayer, name.empty() ? key : name); });
}

/// Imports `bytes` under `name` and binds them to a new fill layer's base colour; returns the layer.
Id ImportBound(Session& s, const std::string& key, const std::string& bytes, const std::string& name,
               RequestOutcome* outcome = nullptr) {
    Id uid = kNoId;
    RequestOutcome result = s.store->Submit(*s.doc, Req(key, s.doc->revision(), name), [&](Edit& e) {
        const std::string sha = s.store->StageResource(bytes, "image/png");
        CHECK(s.store->ReadResource(sha) == bytes);  // staged bytes read in the transaction (decision 240)
        e.project().resources[sha].push_back(Meta(e.AllocateId(), name, bytes.size()));
        uid = e.Insert(kTop, NodeType::FillLayer, name);
        Layer& layer = *FindLayer(e.project(), uid);
        layer.fill->sources[ChannelType::BaseColor] = Source{BitmapSource{{sha, std::nullopt, {}}, "sRGB", {}}};
        layer.fill->active_channels = {ChannelType::BaseColor};
    });
    if (outcome != nullptr) *outcome = result;
    return uid;
}

bool Committed(const RequestOutcome& outcome) {
    return outcome.decision.admission == Admission::execute && outcome.result &&
           outcome.result->status == ResultStatus::committed;
}

std::int64_t Count(Container& c, const std::string& sql) {
    Statement q(c, sql);
    return q.Step() ? q.Int(0) : -1;
}

std::string StoredManifest(Container& c, std::int64_t revision) {
    Statement q(c, "SELECT manifest FROM revision WHERE revision = ?");
    q.Bind(1, revision);
    if (!q.Step()) throw Failure{"no revision " + std::to_string(revision)};
    return Decompress(q.Blob(0));
}

/// Runs this executable again with `args`; returns its exit code.
DWORD RunChild(const std::vector<std::string>& args) {
#ifndef _WIN32
    return Wait(StartChild(args));
#else
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string command = std::string("\"") + exe + "\"";
    for (const std::string& arg : args) command += " \"" + arg + "\"";
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        throw Failure{"cannot start the child process"};
    }
    WaitForSingleObject(process.hProcess, 300000);
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code;
#endif
}

// ── 2.2 Schema, journal mode, foreign keys, zstd payloads ───────────────────────────────────

void SchemaAndPragmas() {
    const fs::path dir = WorkDir("schema");
    const fs::path path = CreateProject(dir);
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "a", 0)));
    }
    Container c = Container::Open(path);
    for (const char* table : {"meta", "revision", "blob", "blob_meta", "plane", "plane_version", "plane_chunk",
                              "operation", "cache", "checkpoint", "locator"}) {
        CHECK(c.HasTable(table));
    }
    {
        Statement q(c, "PRAGMA journal_mode");
        CHECK(q.Step() && q.Text(0) == "delete");
    }
    CHECK(Count(c, "PRAGMA foreign_keys") == 1);
    const auto fk = EXPECT_THROW(StoreError, c.Exec("INSERT INTO operation (idempotency_key, committed_revision) VALUES ('x', 999)"));
    CHECK(Contains(fk.what(), "FOREIGN KEY"));
    CHECK(c.Meta("format_version") == "1.0.0");
    CHECK(c.Meta("project_uuid") == std::string(kUuid));
    CHECK(c.Meta("operation_horizon_revision") == "0");
    CHECK(c.Meta("compat_profile") == "painter-12.1-api-0.3.7");
    {
        Statement q(c, "SELECT manifest, manifest_sha256, kind, parent FROM revision WHERE revision = 1");
        CHECK(q.Step());
        const std::string frame = q.Blob(0);
        CHECK(frame.size() >= 4 && frame.compare(0, 4, "\x28\xb5\x2f\xfd") == 0);  // zstd frame magic
        const std::string text = Decompress(frame);
        CHECK(Sha256Hex(text) == q.Text(1));
        CHECK(text == SaveManifest(LoadManifest(text)));  // canonical
        CHECK(q.Text(2) == "mutation");
        CHECK(q.Int(3) == 0);
    }
    {
        Statement q(c, "SELECT outcome FROM operation WHERE idempotency_key = 'a'");
        CHECK(q.Step());
        const json::Value outcome = json::Parse(Decompress(q.Blob(0)));
        CHECK(std::get<json::Object>(outcome.data).at("committed_revision") == json::Value(1));
    }
    CHECK(!fs::exists(dir / "project.uzp-wal") && !fs::exists(dir / "project.uzp-journal"));
    EXPECT_THROW(StoreError, ProjectStore::Create(path, NewState()));  // exists
}

// ── 3.1 Commit atomicity ─────────────────────────────────────────────────────────────────────

void CommitAtomicity() {
    const fs::path dir = WorkDir("atomicity");
    const fs::path path = CreateProject(dir);
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "first", 0)));
    }
    const std::string before = ReadBytes(path);
    // The child dies while SQLite writes the database pages of the commit: the journal is hot.
    CHECK(RunChild({"child", "kill-during-commit", path.string()}) == fault::kKillExitCode);
    CHECK(fs::exists(dir / "project.uzp-journal"));
    CHECK(ReadBytes(path) != before);  // torn: the child wrote part of the new state

    {
        Session s = OpenSession(path);  // rolls the hot journal back
        CHECK(s.report.ok());
        CHECK(s.doc->revision() == 1);
        CHECK(!s.doc->FindOperation("killed"));
        Container& c = s.store->container();
        CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 2);
        CHECK(Count(c, "SELECT COUNT(*) FROM operation WHERE idempotency_key = 'killed'") == 0);
        CHECK(Count(c, "SELECT COUNT(*) FROM blob") == 0);
        CHECK(!fs::exists(dir / "project.uzp-journal"));
        // The same request completes now: the new revision with its operation row.
        const RequestOutcome done = s.store->Submit(*s.doc, Req("killed", 1), [&](Edit& e) {
            const std::string sha = s.store->StageResource(Noise(200000, 7), "image/png");
            e.project().resources[sha] = {Meta(e.AllocateId(), "killed.png", 200000)};
            e.Insert(kTop, NodeType::FillLayer, "killed");
        });
        CHECK(Committed(done));
        CHECK(done.result->revision == 2);
    }
    Session s = OpenSession(path);
    CHECK(s.doc->revision() == 2);
    const auto record = s.doc->FindOperation("killed");
    CHECK(record && record->committed_revision == 2);
    CHECK(Count(s.store->container(), "SELECT revision FROM checkpoint WHERE name = 'current'") == 2);
}

// ── 3.2 Disk full during commit ──────────────────────────────────────────────────────────────

void DiskFull() {
    const fs::path dir = WorkDir("disk-full");
    const fs::path path = CreateProject(dir);
    Session s = OpenSession(path);
    CHECK(Committed(AddLayer(s, "first", 0)));
    const Snapshot before = s.doc->snapshot();

    fault::Arm(fault::Fault::disk_full);
    RequestOutcome full;
    ImportBound(s, "big", Noise(512 * 1024, 11), "big.png", &full);
    fault::Arm(fault::Fault::none);
    CHECK(full.result && full.result->status == ResultStatus::failed);
    CHECK(Contains(full.result->error, "disk_full"));
    CHECK(Contains(full.result->error, "database or disk is full"));
    CHECK(s.doc->revision() == 1 && *s.doc->snapshot().project == *before.project);
    CHECK(!s.doc->FindOperation("big"));
    Container& c = s.store->container();
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 2);
    CHECK(Count(c, "SELECT COUNT(*) FROM operation") == 1);
    CHECK(Count(c, "SELECT COUNT(*) FROM blob") == 0);
    CHECK(Count(c, "SELECT revision FROM checkpoint WHERE name = 'current'") == 1);
    {
        Statement q(c, "PRAGMA integrity_check");
        CHECK(q.Step() && q.Text(0) == "ok");
    }
    // A failed mutation wrote no row: its retry is an unknown key with a current precondition.
    RequestOutcome retry;
    ImportBound(s, "big", Noise(512 * 1024, 11), "big.png", &retry);
    CHECK(Committed(retry) && retry.result->revision == 2);
    s.doc.reset();
    s.store.reset();
    Session reopened = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
    CHECK(reopened.report.ok());
    CHECK(reopened.doc->revision() == 2);
}

// ── 3.3 Corrupt blob, corrupt manifest ───────────────────────────────────────────────────────

void CorruptBlob() {
    const fs::path dir = WorkDir("corrupt-blob");
    const fs::path path = CreateProject(dir);
    const std::string bytes = "original resource bytes, stored unmodified";
    const std::string sha = Sha256Hex(bytes);
    Id uid = kNoId;
    {
        Session s = OpenSession(path);
        uid = ImportBound(s, "import", bytes, "cloth.png");
        CHECK(s.store->ReadResource(sha) == bytes);
    }
    {
        // Altered content in a valid zstd frame of the same size.
        Container c = Container::Open(path);
        std::string altered = bytes;
        altered[0] = 'O';
        Statement q(c, "UPDATE blob SET data = ? WHERE sha256 = ?");
        q.BindBlob(1, Compress(altered)).Bind(2, sha).Run();
    }
    {
        Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
        CHECK(s.report.corrupt.size() == 1);
        const CorruptItem& item = s.report.corrupt[0];
        CHECK(item.kind == "blob" && item.key == sha);
        CHECK(item.nodes.size() == 1 && item.nodes[0].id == uid);
        CHECK(Contains(item.nodes[0].path, "sources.BaseColor.resource.sha256"));
        CHECK(s.report.missing.empty());
    }
    {
        Session s = OpenSession(path);  // standard verification does not hash blobs
        CHECK(s.report.ok());
        const auto error = EXPECT_THROW(CorruptionError, s.store->ReadResource(sha));
        CHECK(error.code() == StoreError::Code::corrupt);
        CHECK(error.item().kind == "blob" && error.item().nodes.size() == 1 && error.item().nodes[0].id == uid);
        CHECK(Contains(error.what(), "node " + std::to_string(uid)));
    }
    {
        // A damaged frame: the zstd checksum or the hash catches it.
        Container c = Container::Open(path);
        std::string frame = Compress(bytes);
        frame[frame.size() / 2] = static_cast<char>(frame[frame.size() / 2] ^ 0x5a);
        Statement q(c, "UPDATE blob SET data = ? WHERE sha256 = ?");
        q.BindBlob(1, frame).Bind(2, sha).Run();
    }
    Session s = OpenSession(path);
    const auto error = EXPECT_THROW(CorruptionError, s.store->ReadResource(sha));
    CHECK(error.item().nodes.size() == 1 && error.item().nodes[0].id == uid);
}

void CorruptManifest() {
    const fs::path dir = WorkDir("corrupt-manifest");
    const fs::path path = CreateProject(dir);
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "a", 0)));
        CHECK(Committed(AddLayer(s, "b", 1)));
    }
    const auto tamper = [&](std::int64_t revision) {
        Container c = Container::Open(path);
        std::string text = StoredManifest(c, revision);
        const std::size_t at = text.find("\"M_body\"");
        CHECK(at != std::string::npos);
        text.replace(at, 8, "\"M_bodx\"");
        Statement q(c, "UPDATE revision SET manifest = ? WHERE revision = ?");
        q.BindBlob(1, Compress(text)).Bind(2, revision).Run();
    };
    // An older revision: the file opens, and the report names the revision.
    tamper(1);
    {
        Session s = OpenSession(path);
        CHECK(s.report.corrupt.size() == 1);
        CHECK(s.report.corrupt[0].kind == "manifest" && s.report.corrupt[0].key == "1");
        CHECK(Contains(s.report.corrupt[0].detail, "manifest_sha256"));
        CHECK(s.doc->revision() == 2);
    }
    // The current revision: opening fails with the corruption.
    tamper(2);
    const auto error = EXPECT_THROW(CorruptionError, ProjectStore::Open(path));
    CHECK(error.item().kind == "manifest" && error.item().key == "2");
    CHECK(Contains(error.what(), "manifest_sha256"));
}

// A file whose SQLite structure is damaged (B9 of parity/reports/phase2/practical-e2e.md: 64 KiB
// overwritten with 0xAB in the middle of the file) is refused on open, before anything is read
// from it or written to it: no commit can land in a damaged b-tree.
void CorruptStructure() {
    const fs::path dir = WorkDir("corrupt-structure");
    const fs::path path = CreateProject(dir);
    {
        Session s = OpenSession(path);
        ImportBound(s, "import", Noise(std::size_t{1} << 20, 9), "noise.png");  // overflow pages fill the file
        CHECK(Committed(AddLayer(s, "after", s.doc->revision())));
    }
    std::string bytes = ReadBytes(path);
    bytes.replace(bytes.size() / 2, 65536, 65536, static_cast<char>(0xAB));
    WriteBytes(path, bytes);
    {
        Container c = Container::OpenReadOnly(path);
        CHECK(!QuickCheck(c, 8).empty());
    }
    for (const VerifyLevel level : {VerifyLevel::standard, VerifyLevel::full}) {
        const auto error =
            EXPECT_THROW(CorruptionError, ProjectStore::Open(path, OpenOptions{level, VersionPolicy::Current()}));
        CHECK(error.code() == StoreError::Code::corrupt);
        CHECK(error.item().kind == "sqlite" && error.item().key == "quick_check");
        CHECK(Contains(error.what(), "nothing is written to it: ") && Contains(error.what(), "page"));
        CHECK(ReadBytes(path) == bytes && !fs::exists(LockPath(path)));
    }
}

// ── 3.4 Commit then die ──────────────────────────────────────────────────────────────────────

void CommitThenDie() {
    const fs::path dir = WorkDir("commit-then-die");
    const fs::path path = CreateProject(dir);
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "first", 0)));
    }
    // The child commits durably and dies before its result is returned.
    CHECK(RunChild({"child", "kill-after-commit", path.string()}) == fault::kKillExitCode);

    Session s = OpenSession(path);
    CHECK(s.report.ok());
    CHECK(s.doc->revision() == 2);
    Container& c = s.store->container();
    const std::int64_t revisions = Count(c, "SELECT COUNT(*) FROM revision");
    CHECK(revisions == 3);
    // The retry (same key, same request, its original precondition) returns the stored outcome.
    const RequestOutcome retry = AddLayer(s, "killed", 1);
    CHECK(retry.decision.admission == Admission::stored_outcome);
    CHECK(!retry.result && retry.decision.record);
    CHECK(retry.decision.record->committed_revision == 2);
    CHECK(retry.decision.record->request_hash == Req("killed", 1).request_hash());
    CHECK(std::get<json::Object>(retry.decision.record->outcome.data).at("status") == json::Value("committed"));
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == revisions);
    // A changed request with the same key is a conflict, and creates nothing.
    const RequestOutcome changed = AddLayer(s, "killed", 1, "another name");
    CHECK(changed.decision.admission == Admission::idempotency_conflict);
    CHECK(!changed.result && changed.decision.record->committed_revision == 2);
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == revisions);
    // Still the stored outcome once the current revision is newer.
    CHECK(Committed(AddLayer(s, "later", 2)));
    const RequestOutcome late = AddLayer(s, "killed", 1);
    CHECK(late.decision.admission == Admission::stored_outcome && late.decision.current_revision == 3);
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == revisions + 1);
}

// ── 3.5 Unknown-key rules against the stored rows ────────────────────────────────────────────

void UnknownKeyRules() {
    const fs::path dir = WorkDir("unknown-key");
    const fs::path path = CreateProject(dir);
    Session s = OpenSession(path);
    Container& c = s.store->container();

    const RequestOutcome missing = AddLayer(s, "u1", std::nullopt);
    CHECK(missing.decision.admission == Admission::outcome_unknown && missing.decision.current_revision == 0);
    CHECK(!missing.result);
    const RequestOutcome stale = AddLayer(s, "u2", 5);
    CHECK(stale.decision.admission == Admission::stale_revision);
    CHECK(stale.decision.expected_revision == 5 && stale.decision.current_revision == 0);
    const RequestOutcome run = AddLayer(s, "u3", 0);
    CHECK(Committed(run) && run.result->revision == 1);
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 2);
    CHECK(Committed(AddLayer(s, "u4", 1)));

    // The horizon comes from meta.operation_horizon_revision: a precondition below it is expired.
    c.SetMeta("operation_horizon_revision", "1");
    const RequestOutcome expired = AddLayer(s, "u5", 0);
    CHECK(expired.decision.admission == Admission::outcome_unknown && expired.decision.current_revision == 2);
    const RequestOutcome at_horizon = AddLayer(s, "u6", 1);
    CHECK(at_horizon.decision.admission == Admission::stale_revision);

    // Stored rows that cannot be read: the call cannot be resolved and is not executed.
    {
        Statement q(c, "UPDATE operation SET outcome = ? WHERE idempotency_key = 'u3'");
        q.BindBlob(1, "not zstd").Run();
    }
    const RequestOutcome unreadable = AddLayer(s, "u3", 2);
    CHECK(unreadable.decision.admission == Admission::outcome_unknown && !unreadable.result);
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 3);
    s.doc.reset();
    s.store.reset();
    // Reopened, the row is reported and its key still cannot be executed again.
    Session reopened = OpenSession(path);
    CHECK(reopened.report.corrupt.size() == 1);
    CHECK(reopened.report.corrupt[0].kind == "operation" && reopened.report.corrupt[0].key == "u3");
    CHECK(!reopened.doc->FindOperation("u3") && reopened.doc->FindOperation("u4"));
    CHECK(AddLayer(reopened, "u3", 2).decision.admission == Admission::outcome_unknown);
    CHECK(Count(reopened.store->container(), "SELECT COUNT(*) FROM revision") == 3);
}

// ── 3.6 Deduplication ────────────────────────────────────────────────────────────────────────

void Deduplication() {
    const fs::path dir = WorkDir("dedup");
    const fs::path path = CreateProject(dir);
    const std::string bytes = Noise(64 * 1024, 3);
    const std::string sha = Sha256Hex(bytes);
    Session s = OpenSession(path);
    ImportBound(s, "import-a", bytes, "a.png");
    ImportBound(s, "import-b", bytes, "b.png");
    Container& c = s.store->container();
    CHECK(Count(c, "SELECT COUNT(*) FROM blob") == 1);
    CHECK(Count(c, "SELECT COUNT(*) FROM blob_meta WHERE sha256 = '" + sha + "'") == 2);
    {
        Statement q(c, "SELECT name, usage, color_space FROM blob_meta ORDER BY name");
        CHECK(q.Step() && q.Text(0) == "a.png" && q.Text(1) == "TEXTURE" && q.Text(2) == "sRGB");
        CHECK(q.Step() && q.Text(0) == "b.png");
        CHECK(!q.Step());
    }
    {
        Statement q(c, "SELECT size, zstd_size, length(data), mime FROM blob");
        CHECK(q.Step());
        CHECK(q.Int(0) == static_cast<std::int64_t>(bytes.size()) && q.Int(1) == q.Int(2) && q.Text(3) == "image/png");
    }
    CHECK(s.store->ReadResource(sha) == bytes);  // the original bytes, unmodified
    CHECK(s.doc->snapshot().project->resources.at(sha).size() == 2);
}

// ── 3.7 Versioning ───────────────────────────────────────────────────────────────────────────

void VersioningNewerMajor() {
    const fs::path dir = WorkDir("newer-major");
    const fs::path path = CreateProject(dir);
    Container::Open(path).SetMeta("format_version", "2.0.0");
    const std::string before = ReadBytes(path);
    const auto error = EXPECT_THROW(StoreError, ProjectStore::Open(path));
    CHECK(error.code() == StoreError::Code::version);
    CHECK(Contains(error.what(), "2.0.0") && Contains(error.what(), "newer") && Contains(error.what(), "1.0.0"));
    CHECK(ReadBytes(path) == before);
    CHECK(!fs::exists(dir / "project.uzp-journal"));
}

VersionPolicy NextMinorPolicy() {
    VersionPolicy policy{FormatVersion{1, 1, 0}, {}};
    policy.migrations.push_back(Migration{0, [](json::Object& manifest) { manifest["migrated_to_1_1"] = true; }});
    return policy;
}

void VersioningOlderMinor() {
    const fs::path dir = WorkDir("older-minor");
    Project project = BaseProject();
    project.extra["future_top"] = json::Object{{"kept", json::Array{1, "two"}}};
    project.versions.extra["future_versions_key"] = "kept";
    const fs::path path = CreateProject(dir, {}, project);
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "a", 0)));
    }
    const std::string before = ReadBytes(path);
    {
        Session s = OpenSession(path, OpenOptions{VerifyLevel::standard, NextMinorPolicy()});
        CHECK(s.migrated);
        const Project& p = *s.doc->snapshot().project;
        CHECK(p.versions.format_version == "1.1.0");
        CHECK(p.extra.at("migrated_to_1_1") == json::Value(true));
        CHECK(p.extra.at("future_top") == project.extra.at("future_top"));
        CHECK(p.versions.extra.at("future_versions_key") == json::Value("kept"));
    }
    CHECK(ReadBytes(path) == before);  // nothing written before the next commit
    CHECK(Container::Open(path).Meta("format_version") == "1.0.0");
    {
        Session s = OpenSession(path, OpenOptions{VerifyLevel::standard, NextMinorPolicy()});
        CHECK(Committed(AddLayer(s, "b", 1)));
    }
    {
        Container c = Container::Open(path);
        CHECK(c.Meta("format_version") == "1.1.0");
        const Project now = LoadManifest(StoredManifest(c, 2));
        CHECK(now.versions.format_version == "1.1.0" && now.extra.count("migrated_to_1_1") == 1);
        CHECK(now.extra.at("future_top") == project.extra.at("future_top"));
        CHECK(LoadManifest(StoredManifest(c, 1)).versions.format_version == "1.0.0");  // history unchanged
    }
    {
        Session s = OpenSession(path, OpenOptions{VerifyLevel::standard, NextMinorPolicy()});
        CHECK(!s.migrated);
    }
    // A reader of 1.0 opens the newer minor as it is, unknown keys kept.
    Session s = OpenSession(path);
    CHECK(!s.migrated);
    CHECK(s.doc->snapshot().project->extra.count("migrated_to_1_1") == 1);
    CHECK(Committed(AddLayer(s, "c", 2)));
    CHECK(LoadManifest(StoredManifest(s.store->container(), 3)).extra.count("migrated_to_1_1") == 1);
    // A missing migration step is an explicit error.
    const fs::path other = CreateProject(WorkDir("older-minor-gap"));
    VersionPolicy gap{FormatVersion{1, 2, 0}, {}};
    gap.migrations.push_back(Migration{1, [](json::Object&) {}});
    const auto error = EXPECT_THROW(StoreError, ProjectStore::Open(other, OpenOptions{VerifyLevel::standard, gap}));
    CHECK(error.code() == StoreError::Code::version && Contains(error.what(), "1.0 to 1.1"));
}

// ── 3.8 Portable and non-portable dependencies ───────────────────────────────────────────────

void NonPortableMissing() {
    const fs::path dir = WorkDir("non-portable");
    const fs::path path = CreateProject(dir, CreateOptions{false, {}, {}});
    const fs::path hdri = dir / "studio.hdr";
    const std::string bytes = Noise(4096, 5);
    WriteBytes(hdri, bytes);
    Id uid = kNoId;
    std::string sha;
    {
        Session s = OpenSession(path);
        CHECK(!s.store->portable());
        const RequestOutcome done = s.store->Submit(*s.doc, Req("link", 0), [&](Edit& e) {
            sha = s.store->StageLocator(hdri);
            CHECK(s.store->ReadResource(sha) == bytes);  // a staged locator is read too (decision 240)
            e.project().resources[sha] = {Meta(e.AllocateId(), "studio.hdr", bytes.size())};
            uid = e.Insert(kTop, NodeType::FillLayer, "lit");
            Layer& layer = *FindLayer(e.project(), uid);
            layer.fill->sources[ChannelType::BaseColor] = Source{BitmapSource{{sha, std::nullopt, {}}, "sRGB", {}}};
            layer.fill->active_channels = {ChannelType::BaseColor};
        });
        CHECK(Committed(done));
        CHECK(Count(s.store->container(), "SELECT COUNT(*) FROM blob") == 0);
        CHECK(Count(s.store->container(), "SELECT COUNT(*) FROM locator") == 1);
        CHECK(s.store->ReadResource(sha) == bytes);
    }
    {
        Session s = OpenSession(path);
        CHECK(s.report.ok());
    }
    fs::remove(hdri);
    Session s = OpenSession(path);
    CHECK(s.report.corrupt.empty() && s.report.missing.size() == 1);
    const MissingDependency& missing = s.report.missing[0];
    CHECK(missing.sha256 == sha && missing.reason == "absent" && Contains(missing.path, "studio.hdr"));
    CHECK(missing.nodes.size() == 1 && missing.nodes[0].id == uid);
    const auto error = EXPECT_THROW(StoreError, s.store->ReadResource(sha));
    CHECK(error.code() == StoreError::Code::missing_dependency);
    WriteBytes(hdri, "changed");
    s.doc.reset();
    s.store.reset();  // releases the project lock (one owner at a time)
    {
        Session changed = OpenSession(path);
        CHECK(changed.report.missing.size() == 1 && changed.report.missing[0].reason == "changed");
    }

    // A portable project embeds every dependency: no locators, and no commit without the bytes.
    const fs::path portable = CreateProject(WorkDir("portable"));
    Session p = OpenSession(portable);
    CHECK(p.store->portable());
    CHECK(EXPECT_THROW(StoreError, p.store->StageLocator(hdri)).code() == StoreError::Code::conflict);
    const std::string unknown = Sha256Hex("never staged");
    const RequestOutcome refused = p.store->Submit(*p.doc, Req("unstaged", 0), [&](Edit& e) {
        e.project().resources[unknown] = {Meta(e.AllocateId(), "ghost.png", 12)};
    });
    CHECK(refused.result && refused.result->status == ResultStatus::failed);
    CHECK(Contains(refused.result->error, "missing_resource"));
    CHECK(p.doc->revision() == 0 && Count(p.store->container(), "SELECT COUNT(*) FROM revision") == 1);
}

// ── 2.5 Round trip through the file ──────────────────────────────────────────────────────────

void RoundTrip() {
    const fs::path dir = WorkDir("round-trip");
    const fs::path path = CreateProject(dir);
    Snapshot last;
    std::vector<OperationRecord> records;
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "a", 0)));
        ImportBound(s, "import", "bytes of a bitmap", "bitmap.png");
        CHECK(Committed(AddLayer(s, "c", 2)));
        // A no-op and a failed call write nothing.
        const RequestOutcome noop = s.store->Submit(*s.doc, Req("noop", 3), [](Edit&) {});
        CHECK(noop.result && noop.result->status == ResultStatus::no_op);
        const RequestOutcome failed =
            s.store->Submit(*s.doc, Req("fails", 3), [](Edit&) { throw ValueError("rejected by the call"); });
        CHECK(failed.result && failed.result->status == ResultStatus::failed);
        last = s.doc->snapshot();
        records = s.doc->operations();
    }
    Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
    CHECK(s.report.ok());
    CHECK(s.doc->revision() == 3 && *s.doc->snapshot().project == *last.project);
    CHECK(s.doc->operations() == records && records.size() == 3);
    Container& c = s.store->container();
    CHECK(Count(c, "SELECT COUNT(*) FROM operation") == 3);
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 4);
    {
        Statement q(c, "SELECT manifest_sha256 FROM revision WHERE revision = 3");
        CHECK(q.Step() && q.Text(0) == ManifestDigest(*last.project));
    }
    // Commit extensions run inside the mutation's transaction; one that throws rolls it back.
    std::int64_t seen = -1;
    s.store->AddCommitExtension([&](Container& inner, const Snapshot& snapshot) {
        seen = snapshot.revision;
        CHECK(Count(inner, "SELECT COUNT(*) FROM revision WHERE revision = " + std::to_string(snapshot.revision)) == 0);
        if (snapshot.project->texture_sets[0].stacks[0].root_layers.size() > 4) throw std::runtime_error("plane rows refused");
    });
    CHECK(Committed(AddLayer(s, "d", 3)) && seen == 4);
    const RequestOutcome refused = AddLayer(s, "e", 4);
    CHECK(refused.result && refused.result->status == ResultStatus::failed && seen == 5);
    CHECK(Contains(refused.result->error, "plane rows refused"));
    CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 5 && !s.doc->FindOperation("e"));
}

// ── phase1.5_store-planes: raster planes ─────────────────────────────────────────────────────

/// Deterministic synthetic texels (the test writer of 2.8): xorshift bytes seeded by `seed`.
PlaneImage Synthetic(ChannelFormat format, int width, int height, std::uint64_t seed) {
    PlaneImage image{width, height, format, {}};
    image.texels = Noise(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * TexelBytes(format),
                         seed * 0x9E3779B97F4A7C15ull + 1);
    return image;
}

/// The texel bytes of chunk (x, y) cut out of a whole image.
std::string ChunkOf(const PlaneImage& image, int x, int y) {
    const std::size_t bpt = TexelBytes(image.format);
    const int w = std::min(kChunkSize, image.width - x * kChunkSize);
    const int h = std::min(kChunkSize, image.height - y * kChunkSize);
    std::string out;
    for (int r = 0; r < h; ++r) {
        const std::size_t at = ((static_cast<std::size_t>(y) * kChunkSize + r) * image.width +
                                static_cast<std::size_t>(x) * kChunkSize) * bpt;
        out.append(image.texels, at, static_cast<std::size_t>(w) * bpt);
    }
    return out;
}

/// Flips the bits of `mask` in every byte of texel (x, y) of `image`.
void Poke(PlaneImage& image, int x, int y, char mask) {
    const std::size_t bpt = TexelBytes(image.format);
    const std::size_t at = (static_cast<std::size_t>(y) * image.width + x) * bpt;
    for (std::size_t i = 0; i < bpt; ++i) image.texels[at + i] = static_cast<char>(image.texels[at + i] ^ mask);
}

RequestOutcome Mutate(Session& s, const std::string& key, const std::function<void(Edit&)>& call) {
    return s.store->Submit(*s.doc, Req(key, s.doc->revision()), call);
}

struct PaintPlane {
    Id node = kNoId;
    Id plane = kNoId;
};

/// A new paint layer named `name` with a BaseColor plane on UV tile 1001.
PaintPlane NewPaintPlane(Session& s, Edit& e, const std::string& name, ChannelFormat format, int width, int height) {
    const Id uid = e.Insert(kTop, NodeType::PaintLayer, name);
    return {uid, s.store->CreatePlane(e, PlaneSpec{uid, ChannelType::BaseColor, 1001, format, width, height})};
}

/// The binding of `plane` in `project`.
VersionRef BoundVersion(const Project& project, Id plane) {
    for (const ManifestBinding& binding : ManifestPlaneBindings(ProjectToJson(project))) {
        if (binding.plane_id == plane && binding.version) return *binding.version;
    }
    throw Failure{"plane " + std::to_string(plane) + " is not bound"};
}

std::vector<ChunkRow> VersionChunks(Container& c, std::int64_t version_id) { return ReadChunkRows(c, version_id); }

/// A mutation whose manifest copies the manifest of `revision` (the revert of 09 §4; the project
/// counter never goes back).
RequestOutcome RevertTo(Session& s, const std::string& key, std::int64_t revision) {
    const Project old = LoadManifest(StoredManifest(s.store->container(), revision));
    return Mutate(s, key, [&](Edit& e) {
        const Id next = e.project().next_id;
        e.project() = old;
        e.project().next_id = next;
    });
}

bool HasPlaneItem(const IntegrityReport& report, Id plane, std::string_view detail, Id node) {
    for (const CorruptItem& item : report.corrupt) {
        if (item.kind == "plane" && item.key == std::to_string(plane) && Contains(item.detail, detail) &&
            item.nodes.size() == 1 && item.nodes[0].id == node && Contains(item.nodes[0].path, "plane_versions")) {
            return true;
        }
    }
    return false;
}

// 3.1 Two paint layers with separate planes on the same channel and UV tile.
void PlanesNoAlias() {
    const fs::path dir = WorkDir("planes-no-alias");
    const fs::path path = CreateProject(dir);
    const PlaneImage a0 = Synthetic(ChannelFormat::sRGB8, 2048, 1024, 1);
    const PlaneImage b0 = Synthetic(ChannelFormat::sRGB8, 2048, 1024, 2);
    PaintPlane a, b;
    {
        Session s = OpenSession(path);
        CHECK(Committed(Mutate(s, "paint", [&](Edit& e) {
            a = NewPaintPlane(s, e, "paint A", ChannelFormat::sRGB8, 2048, 1024);
            b = NewPaintPlane(s, e, "paint B", ChannelFormat::sRGB8, 2048, 1024);
            s.store->WritePlane(e, a.plane, a0);
            s.store->WritePlane(e, b.plane, b0);
            CHECK(s.store->ReadPlane(e.project(), a.plane) == a0);  // the staged content
        })));
        CHECK(a.plane != b.plane);
    }
    {
        // Same set, stack, channel and tile; two rows, two versions.
        Container c = Container::Open(path);
        Statement q(c, "SELECT COUNT(*), COUNT(DISTINCT set_id || '/' || stack_id || '/' || channel || '/' || tile_u || '/' || tile_v) FROM plane");
        CHECK(q.Step() && q.Int(0) == 2 && q.Int(1) == 1);
        CHECK(ReadPlaneRow(c, a.plane)->channel == ChannelType::BaseColor && ReadPlaneRow(c, a.plane)->tile_u == 0);
        CHECK(Count(c, "SELECT COUNT(*) FROM plane_version") == 2);
    }
    std::int64_t painted = 0, edited = 0;
    const PlaneImage a1 = [&] {
        PlaneImage image = a0;
        Poke(image, 1500, 700, 0x11);
        return image;
    }();
    {
        Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
        CHECK(s.report.ok() && s.report.collectable.empty());
        painted = s.doc->revision();
        CHECK(s.store->ReadPlane(painted, a.plane) == a0 && s.store->ReadPlane(painted, b.plane) == b0);
        CHECK(Committed(Mutate(s, "edit A", [&](Edit& e) { s.store->WritePlane(e, a.plane, a1); })));
        edited = s.doc->revision();
        CHECK(s.store->ReadPlane(edited, a.plane) == a1);
        CHECK(s.store->ReadPlane(edited, b.plane) == b0);  // byte-identical, untouched
        CHECK(BoundVersion(*s.doc->snapshot().project, b.plane) ==
              BoundVersion(LoadManifest(StoredManifest(s.store->container(), painted)), b.plane));
        CHECK(Committed(RevertTo(s, "revert", painted)));
        CHECK(s.store->ReadPlane(s.doc->revision(), a.plane) == a0);
        CHECK(s.store->ReadPlane(s.doc->revision(), b.plane) == b0);
    }
    Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
    CHECK(s.report.ok());
    const Project& now = *s.doc->snapshot().project;
    CHECK(s.store->ReadPlane(now, a.plane) == a0 && s.store->ReadPlane(now, b.plane) == b0);
    CHECK(s.store->ReadPlane(edited, a.plane) == a1 && s.store->ReadPlane(edited, b.plane) == b0);
    // Neither plane aliases the other: distinct versions, each holding only its own plane's chunks.
    Container& c = s.store->container();
    const VersionRef va = BoundVersion(now, a.plane), vb = BoundVersion(now, b.plane);
    CHECK(va.version_id != vb.version_id && va.chunk_root != vb.chunk_root);
    for (int x = 0; x < 2; ++x) {
        CHECK(s.store->ReadPlaneChunk(s.doc->revision(), a.plane, x, 0) == ChunkOf(a0, x, 0));
        CHECK(s.store->ReadPlaneChunk(s.doc->revision(), b.plane, x, 0) == ChunkOf(b0, x, 0));
    }
    CHECK(Count(c, "SELECT COUNT(*) FROM plane") == 2);
    CHECK(Count(c, "SELECT COUNT(*) FROM plane_version") == 3);  // a0, b0, a1; the revert made none
}

// 3.2 Copy-on-write: an edit of one chunk of a 4×4-chunk plane.
void PlanesCopyOnWrite() {
    const fs::path dir = WorkDir("planes-cow");
    const fs::path path = CreateProject(dir);
    Session s = OpenSession(path);
    Container& c = s.store->container();
    const PlaneImage original = Synthetic(ChannelFormat::L8, 4096, 4096, 3);
    PaintPlane p;
    CHECK(Committed(Mutate(s, "paint", [&](Edit& e) {
        p = NewPaintPlane(s, e, "paint", ChannelFormat::L8, 4096, 4096);
        s.store->WritePlane(e, p.plane, original);
    })));
    const std::int64_t first = s.doc->revision();
    const VersionRef v1 = BoundVersion(*s.doc->snapshot().project, p.plane);
    const std::vector<ChunkRow> rows1 = VersionChunks(c, v1.version_id);
    CHECK(rows1.size() == 16);
    const std::int64_t blobs = Count(c, "SELECT COUNT(*) FROM blob");
    CHECK(blobs == 16);

    PlaneImage edited = original;
    Poke(edited, 2 * kChunkSize + 5, kChunkSize + 9, 0x42);  // inside chunk (2, 1)
    CHECK(Committed(Mutate(s, "edit", [&](Edit& e) { s.store->WritePlane(e, p.plane, edited); })));
    const VersionRef v2 = BoundVersion(*s.doc->snapshot().project, p.plane);
    CHECK(v2.version_id != v1.version_id);
    CHECK(Count(c, "SELECT COUNT(*) FROM blob") == blobs + 1);  // exactly one new chunk blob
    const std::vector<ChunkRow> rows2 = VersionChunks(c, v2.version_id);
    CHECK(rows2.size() == 16);
    int copied = 0;
    for (std::size_t i = 0; i < rows2.size(); ++i) {
        CHECK(rows2[i].x == rows1[i].x && rows2[i].y == rows1[i].y);
        if (rows2[i].sha256 == rows1[i].sha256) {
            ++copied;
        } else {
            CHECK(rows2[i].x == 2 && rows2[i].y == 1);
        }
    }
    CHECK(copied == 15);
    CHECK(VersionChunks(c, v1.version_id) == rows1);  // the previous version is unchanged
    CHECK(s.store->ReadPlane(first, p.plane) == original);
    CHECK(s.store->ReadPlane(s.doc->revision(), p.plane) == edited);

    // Writing the same content again changes nothing: no revision.
    const RequestOutcome same = Mutate(s, "same", [&](Edit& e) { s.store->WritePlane(e, p.plane, edited); });
    CHECK(same.result && same.result->status == ResultStatus::no_op);

    // A committed version refuses any change.
    const std::string vid = std::to_string(v1.version_id);
    CHECK(Contains(EXPECT_THROW(StoreError, c.Exec("INSERT INTO plane_chunk VALUES (" + vid + ", 9, 9, '" + rows1[0].sha256 + "')")).what(),
                   "immutable"));
    CHECK(Contains(EXPECT_THROW(StoreError, c.Exec("UPDATE plane_version SET chunk_root = 'x' WHERE version_id = " + vid)).what(),
                   "immutable"));
    CHECK(Contains(EXPECT_THROW(StoreError, c.Exec("UPDATE plane_chunk SET chunk_x = 7 WHERE version_id = " + vid)).what(),
                   "immutable"));
    CHECK(Contains(EXPECT_THROW(StoreError, c.Exec("UPDATE plane SET width = 1 WHERE plane_id = " + std::to_string(p.plane))).what(),
                   "immutable"));

    // A version no retained manifest binds is listed as collectable, not as a failure.
    c.Exec("INSERT INTO plane_version (version_id, plane_id, created_revision, chunk_root) VALUES (999, " +
           std::to_string(p.plane) + ", 1, '" + ChunkRoot({}) + "')");
    const IntegrityReport report = CheckIntegrity(c, ProjectToJson(*s.doc->snapshot().project), VerifyLevel::full);
    CHECK(report.ok());
    CHECK(report.collectable.size() == 1 && report.collectable[0] == (CollectableRow{"plane_version", 999}));
}

// 3.3 Reads resolve the manifest binding of the requested revision.
void PlanesBindingResolution() {
    const fs::path dir = WorkDir("planes-binding");
    const fs::path path = CreateProject(dir);
    std::vector<std::pair<std::int64_t, PlaneImage>> written;
    PaintPlane p;
    std::int64_t before = 0;
    {
        Session s = OpenSession(path);
        CHECK(Committed(AddLayer(s, "fill", 0)));
        before = s.doc->revision();
        for (std::uint64_t round = 0; round < 3; ++round) {
            const PlaneImage image = Synthetic(ChannelFormat::RGB16, 1024, 2048, 10 + round);
            CHECK(Committed(Mutate(s, "paint " + std::to_string(round), [&](Edit& e) {
                if (round == 0) p = NewPaintPlane(s, e, "paint", ChannelFormat::RGB16, 1024, 2048);
                s.store->WritePlane(e, p.plane, image);
            })));
            written.emplace_back(s.doc->revision(), image);
            CHECK(Committed(AddLayer(s, "unrelated " + std::to_string(round), s.doc->revision())));  // no plane change
        }
    }
    Session s = OpenSession(path);
    for (const auto& [revision, image] : written) {
        CHECK(s.store->ReadPlane(revision, p.plane) == image);
        CHECK(s.store->ReadPlane(revision + 1, p.plane) == image);  // bound unchanged by the next revision
    }
    CHECK(written[0].first < written[1].first && written[1].first < written[2].first);
    const auto unbound = EXPECT_THROW(StoreError, s.store->ReadPlane(before, p.plane));
    CHECK(unbound.code() == StoreError::Code::missing_resource);
}

// 3.4 A chunk without a row reads as the plane's empty value.
void PlanesEmptyChunks() {
    const fs::path dir = WorkDir("planes-empty");
    const fs::path path = CreateProject(dir);
    Session s = OpenSession(path);
    PlaneImage image{3072, 2048, ChannelFormat::RGB16F, {}};
    image.texels.assign(3072u * 2048u * 6u, '\0');
    const PlaneImage noise = Synthetic(ChannelFormat::RGB16F, 3072, 2048, 4);
    for (const auto& [cx, cy] : {std::pair{0, 0}, std::pair{2, 1}}) {
        for (int y = 0; y < kChunkSize; ++y) {
            const std::size_t at = ((static_cast<std::size_t>(cy) * kChunkSize + y) * 3072 + cx * kChunkSize) * 6;
            std::copy_n(noise.texels.data() + at, kChunkSize * 6, image.texels.data() + at);
        }
    }
    PaintPlane p, empty;
    CHECK(Committed(Mutate(s, "paint", [&](Edit& e) {
        p = NewPaintPlane(s, e, "sparse", ChannelFormat::RGB16F, 3072, 2048);
        empty = NewPaintPlane(s, e, "untouched", ChannelFormat::RGB16F, 3072, 2048);
        s.store->WritePlane(e, p.plane, image);
    })));
    Container& c = s.store->container();
    const std::int64_t revision = s.doc->revision();
    const VersionRef ref = BoundVersion(*s.doc->snapshot().project, p.plane);
    const std::vector<ChunkRow> rows = VersionChunks(c, ref.version_id);
    CHECK(rows.size() == 2 && rows[0].x == 0 && rows[0].y == 0 && rows[1].x == 2 && rows[1].y == 1);
    CHECK(s.store->ReadPlaneChunk(revision, p.plane, 1, 1) == std::string(std::size_t{kChunkSize} * kChunkSize * 6, '\0'));
    CHECK(s.store->ReadPlaneChunk(revision, p.plane, 2, 1) == ChunkOf(image, 2, 1));
    CHECK(s.store->ReadPlane(revision, p.plane) == image);
    // chunk_root: SHA-256 of the canonical JSON of the sorted (chunk_x, chunk_y, sha256) list.
    const std::string expected = Sha256Hex("[[0,0,\"" + rows[0].sha256 + "\"],[2,1,\"" + rows[1].sha256 + "\"]]");
    CHECK(ChunkRoot(rows) == expected && ref.chunk_root == expected);
    CHECK(ChunkRoot({rows[1], rows[0]}) == expected);
    {
        Statement q(c, "SELECT chunk_root FROM plane_version WHERE version_id = ?");
        q.Bind(1, ref.version_id);
        CHECK(q.Step() && q.Text(0) == expected);
    }
    // A plane never written has a version without chunk rows and reads as empty.
    const VersionRef none = BoundVersion(*s.doc->snapshot().project, empty.plane);
    CHECK(VersionChunks(c, none.version_id).empty() && none.chunk_root == Sha256Hex("[]"));
    const PlaneImage blank = s.store->ReadPlane(revision, empty.plane);
    CHECK(blank.width == 3072 && blank.texels == std::string(3072u * 2048u * 6u, '\0'));
}

// 3.5 Every channel format round-trips bit-exact, the mono plane of a mask stack included.
void PlanesNativeFormats() {
    const fs::path dir = WorkDir("planes-formats");
    const fs::path path = CreateProject(dir);
    const std::vector<ChannelFormat> formats = {ChannelFormat::sRGB8, ChannelFormat::L8,     ChannelFormat::RGB8,
                                                ChannelFormat::L16,   ChannelFormat::RGB16,  ChannelFormat::L16F,
                                                ChannelFormat::RGB16F, ChannelFormat::L32F,  ChannelFormat::RGB32F};
    CHECK(formats.size() == EnumTable<ChannelFormat>::names.size());
    std::vector<std::pair<Id, PlaneImage>> planes;
    {
        Session s = OpenSession(path);
        CHECK(Committed(Mutate(s, "formats", [&](Edit& e) {
            for (std::size_t i = 0; i < formats.size(); ++i) {
                const PlaneImage image = Synthetic(formats[i], 1500, 700, 20 + i);  // partial edge chunks
                const PaintPlane p = NewPaintPlane(s, e, "paint " + std::string(ToString(formats[i])), formats[i], 1500, 700);
                s.store->WritePlane(e, p.plane, image);
                planes.emplace_back(p.plane, image);
            }
            const Id holder = e.Insert(kTop, NodeType::FillLayer, "masked");
            FindLayer(e.project(), holder)->mask = Mask{};
            const Id effect = e.Insert(InsertPosition::Inside(holder, NodeStack::Mask), NodeType::PaintEffect, "mask paint");
            const PlaneImage mono = Synthetic(ChannelFormat::L8, 512, 512, 40);
            const Id plane = s.store->CreatePlane(e, PlaneSpec{effect, std::nullopt, 1001, ChannelFormat::L8, 512, 512});
            CHECK(FindEffect(e.project(), effect)->paint->mono_plane == plane);
            s.store->WritePlane(e, plane, mono);
            planes.emplace_back(plane, mono);
        })));
    }
    Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
    CHECK(s.report.ok());
    for (const auto& [plane, image] : planes) {
        const PlaneImage back = s.store->ReadPlane(s.doc->revision(), plane);
        CHECK(back == image);
        const std::optional<PlaneRow> row = ReadPlaneRow(s.store->container(), plane);
        CHECK(row && row->format == image.format && row->width == image.width && row->chunk_size == kChunkSize);
        CHECK(s.store->ReadPlaneChunk(s.doc->revision(), plane, row->chunks_x() - 1, 0) ==
              ChunkOf(image, row->chunks_x() - 1, 0));
    }
    CHECK(!ReadPlaneRow(s.store->container(), planes.back().first)->channel);  // the mask plane has no channel
}

// 3.6 A worker killed between the plane rows and the revision row.
void PlanesInterruptedCommit() {
    const fs::path dir = WorkDir("planes-interrupted");
    const fs::path path = CreateProject(dir);
    const PlaneImage original = Synthetic(ChannelFormat::L8, 2048, 2048, 50);
    PaintPlane p;
    {
        Session s = OpenSession(path);
        CHECK(Committed(Mutate(s, "paint", [&](Edit& e) {
            p = NewPaintPlane(s, e, "paint", ChannelFormat::L8, 2048, 2048);
            s.store->WritePlane(e, p.plane, original);
        })));
    }
    std::string manifest;
    std::int64_t versions = 0, chunks = 0, blobs = 0;
    {
        Container c = Container::Open(path);
        manifest = StoredManifest(c, 1);
        versions = Count(c, "SELECT COUNT(*) FROM plane_version");
        chunks = Count(c, "SELECT COUNT(*) FROM plane_chunk");
        blobs = Count(c, "SELECT COUNT(*) FROM blob");
    }
    CHECK(RunChild({"child", "kill-in-plane-commit", path.string()}) == fault::kKillExitCode);

    {
        Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
        CHECK(s.report.ok() && s.report.collectable.empty());
        CHECK(s.doc->revision() == 1);
        Container& c = s.store->container();
        CHECK(Count(c, "SELECT COUNT(*) FROM revision") == 2);
        CHECK(StoredManifest(c, 1) == manifest);
        CHECK(SaveManifest(*s.doc->snapshot().project) == manifest);
        CHECK(s.store->ReadPlane(1, p.plane) == original);
        CHECK(Count(c, "SELECT COUNT(*) FROM plane_version") == versions);
        CHECK(Count(c, "SELECT COUNT(*) FROM plane_chunk") == chunks);
        CHECK(Count(c, "SELECT COUNT(*) FROM blob") == blobs);
        CHECK(!s.doc->FindOperation("killed-plane"));
        // The edit commits now.
        const PlaneImage next = Synthetic(ChannelFormat::L8, 2048, 2048, 51);
        CHECK(Committed(s.store->Submit(*s.doc, Req("killed-plane", 1), [&](Edit& e) { s.store->WritePlane(e, p.plane, next); })));
        CHECK(s.store->ReadPlane(2, p.plane) == next && s.store->ReadPlane(1, p.plane) == original);
    }
    Session s = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
    CHECK(s.report.ok() && s.doc->revision() == 2);
}

// 3.7 Corruption: a chunk blob with altered bytes; a chunk row that no longer hashes to chunk_root.
void PlanesCorruption() {
    const PlaneImage a0 = Synthetic(ChannelFormat::sRGB8, 2048, 1024, 60);
    const PlaneImage b0 = Synthetic(ChannelFormat::sRGB8, 2048, 1024, 61);
    const auto make = [&](const std::string& name, PaintPlane& a, PaintPlane& b) {
        const fs::path path = CreateProject(WorkDir(name));
        Session s = OpenSession(path);
        CHECK(Committed(Mutate(s, "paint", [&](Edit& e) {
            a = NewPaintPlane(s, e, "paint A", ChannelFormat::sRGB8, 2048, 1024);
            b = NewPaintPlane(s, e, "paint B", ChannelFormat::sRGB8, 2048, 1024);
            s.store->WritePlane(e, a.plane, a0);
            s.store->WritePlane(e, b.plane, b0);
        })));
        return path;
    };

    // A chunk blob whose bytes were altered on disk (a valid frame of other bytes).
    PaintPlane a, b;
    fs::path path = make("planes-corrupt-blob", a, b);
    {
        Container c = Container::Open(path);
        const std::string sha = Sha256Hex(ChunkOf(a0, 1, 0));
        std::string altered = ChunkOf(a0, 1, 0);
        altered[17] = static_cast<char>(altered[17] ^ 0x01);
        Statement q(c, "UPDATE blob SET data = ? WHERE sha256 = ?");
        q.BindBlob(1, Compress(altered)).Bind(2, sha).Run();
    }
    {
        Session s = OpenSession(path);  // on open
        CHECK(s.report.corrupt.size() == 1);
        CHECK(HasPlaneItem(s.report, a.plane, "SHA-256 mismatch", a.node));
        const auto error = EXPECT_THROW(CorruptionError, s.store->ReadPlane(1, a.plane));
        CHECK(error.item().kind == "plane" && error.item().key == std::to_string(a.plane));
        CHECK(Contains(error.what(), "SHA-256 mismatch") && Contains(error.what(), "node " + std::to_string(a.node)));
        CHECK(s.store->ReadPlane(1, b.plane) == b0);  // the other layer is intact
    }
    {
        Container c = Container::Open(path);  // inspect --verify
        const IntegrityReport report = CheckIntegrity(c, json::Parse(StoredManifest(c, 1)), VerifyLevel::full);
        CHECK(report.corrupt.size() == 1 && HasPlaneItem(report, a.plane, "SHA-256 mismatch", a.node));
    }

    // A plane_chunk row changed to reference another blob.
    path = make("planes-corrupt-row", a, b);
    {
        Container c = Container::Open(path);
        c.Exec("DROP TRIGGER plane_chunk_immutable");  // tampering outside the store
        const VersionRef ref = BoundVersion(LoadManifest(StoredManifest(c, 1)), b.plane);
        Statement q(c, "UPDATE plane_chunk SET sha256 = ? WHERE version_id = ? AND chunk_x = 0 AND chunk_y = 0");
        q.Bind(1, Sha256Hex(ChunkOf(a0, 0, 0))).Bind(2, ref.version_id).Run();
    }
    {
        Container c = Container::Open(path);  // inspect --verify
        const IntegrityReport report = CheckIntegrity(c, json::Parse(StoredManifest(c, 1)), VerifyLevel::full);
        CHECK(report.corrupt.size() == 1 && HasPlaneItem(report, b.plane, "chunk_root mismatch", b.node));
    }
    Session s = OpenSession(path);  // on open
    CHECK(s.report.corrupt.size() == 1 && HasPlaneItem(s.report, b.plane, "chunk_root mismatch", b.node));
    const auto error = EXPECT_THROW(CorruptionError, s.store->ReadPlane(1, b.plane));
    CHECK(Contains(error.what(), "chunk_root mismatch") && Contains(error.what(), "node " + std::to_string(b.node)));
    CHECK(s.store->ReadPlane(1, a.plane) == a0);
}

// 2.1, 2.5, 2.7: the commit binds exactly the planes the nodes hold; plane rows are not unique.
void PlanesBindingRules() {
    const fs::path dir = WorkDir("planes-rules");
    const fs::path path = CreateProject(dir);
    Session s = OpenSession(path);
    Container& c = s.store->container();
    // A plane id set by hand has no content binding: the commit refuses it and writes nothing.
    const RequestOutcome unbound = Mutate(s, "unbound", [&](Edit& e) {
        const Id uid = e.Insert(kTop, NodeType::PaintLayer, "hand made");
        FindLayer(e.project(), uid)->paint->planes[ChannelType::BaseColor] = e.AllocateId();
    });
    CHECK(unbound.result && unbound.result->status == ResultStatus::failed);
    CHECK(Contains(unbound.result->error, "without a content binding"));
    CHECK(s.doc->revision() == 0 && Count(c, "SELECT COUNT(*) FROM plane") == 0);
    // A binding of a plane the node does not hold is refused too.
    const RequestOutcome stray = Mutate(s, "stray", [&](Edit& e) {
        const Id uid = e.Insert(kTop, NodeType::PaintLayer, "stray");
        FindLayer(e.project(), uid)->paint->extra["plane_versions"] =
            json::Object{{"77", VersionRef{1, ChunkRoot({})}.ToJson()}};
    });
    CHECK(stray.result && stray.result->status == ResultStatus::failed && Contains(stray.result->error, "does not hold"));
    // Wrong image size, a second plane on one channel, a fill layer: rejected by the call.
    PaintPlane p;
    const RequestOutcome wrong = Mutate(s, "wrong", [&](Edit& e) {
        p = NewPaintPlane(s, e, "paint", ChannelFormat::L8, 256, 256);
        s.store->WritePlane(e, p.plane, Synthetic(ChannelFormat::L8, 128, 128, 1));
    });
    CHECK(wrong.result && wrong.result->status == ResultStatus::failed && Contains(wrong.result->error, "256x256"));
    const RequestOutcome twice = Mutate(s, "twice", [&](Edit& e) {
        p = NewPaintPlane(s, e, "paint", ChannelFormat::L8, 256, 256);
        s.store->CreatePlane(e, PlaneSpec{p.node, ChannelType::BaseColor, 1001, ChannelFormat::L8, 256, 256});
    });
    CHECK(twice.result && twice.result->status == ResultStatus::failed && Contains(twice.result->error, "already holds"));
    const RequestOutcome fill = Mutate(s, "fill", [&](Edit& e) {
        const Id uid = e.Insert(kTop, NodeType::FillLayer, "fill");
        s.store->CreatePlane(e, PlaneSpec{uid, ChannelType::BaseColor, 1001, ChannelFormat::L8, 256, 256});
    });
    CHECK(fill.result && fill.result->status == ResultStatus::failed && Contains(fill.result->error, "not a paint"));
    const RequestOutcome tile = Mutate(s, "tile", [&](Edit& e) {
        const Id uid = e.Insert(kTop, NodeType::PaintLayer, "udim");
        s.store->CreatePlane(e, PlaneSpec{uid, ChannelType::BaseColor, 1002, ChannelFormat::L8, 256, 256});
    });
    CHECK(tile.result && tile.result->status == ResultStatus::failed && Contains(tile.result->error, "UV tile 1002"));
    CHECK(s.doc->revision() == 0 && Count(c, "SELECT COUNT(*) FROM plane_version") == 0);

    // Three planes on one set/stack/channel/tile coexist; deleting a node drops its binding.
    std::vector<PaintPlane> three(3);
    CHECK(Committed(Mutate(s, "three", [&](Edit& e) {
        for (int i = 0; i < 3; ++i) {
            three[static_cast<std::size_t>(i)] = NewPaintPlane(s, e, "layer " + std::to_string(i), ChannelFormat::L8, 256, 256);
            s.store->WritePlane(e, three[static_cast<std::size_t>(i)].plane, Synthetic(ChannelFormat::L8, 256, 256, 70 + static_cast<std::uint64_t>(i)));
        }
    })));
    CHECK(Count(c, "SELECT COUNT(*) FROM plane") == 3);
    CHECK(Committed(Mutate(s, "delete", [&](Edit& e) {
        auto& layers = e.project().texture_sets[0].stacks[0].root_layers;
        layers.erase(std::remove_if(layers.begin(), layers.end(), [&](const Layer& l) { return l.uid == three[0].node; }),
                     layers.end());
    })));
    CHECK(ManifestPlaneBindings(ProjectToJson(*s.doc->snapshot().project)).size() == 2);
    CHECK(s.store->ReadPlane(1, three[0].plane) == Synthetic(ChannelFormat::L8, 256, 256, 70));  // still in history
    s.doc.reset();
    s.store.reset();
    Session reopened = OpenSession(path);
    CHECK(reopened.report.ok() && reopened.report.collectable.empty());

    // A new project holds no planes.
    Project with_plane = BaseProject();
    const Id painted = InsertNode(with_plane, kTop, NodeType::PaintLayer, "paint");
    FindLayer(with_plane, painted)->paint->planes[ChannelType::BaseColor] = with_plane.AllocateId();
    EXPECT_THROW(ValueError, ProjectStore::Create(dir / "with-plane.uzp", NewState(with_plane)));
    CHECK(!fs::exists(dir / "with-plane.uzp"));
}

// ── Child processes ──────────────────────────────────────────────────────────────────────────

int Child(const std::string& fault_name, const fs::path& path) {
    Session s = OpenSession(path);
    const std::int64_t base = s.doc->revision();
    if (fault_name == "kill-during-commit") {
        fault::Arm(fault::Fault::kill_during_commit);
        s.store->Submit(*s.doc, Req("killed", base), [&](Edit& e) {
            const std::string sha = s.store->StageResource(Noise(200000, 7), "image/png");
            e.project().resources[sha] = {Meta(e.AllocateId(), "killed.png", 200000)};
            e.Insert(kTop, NodeType::FillLayer, "killed");
        });
    } else if (fault_name == "kill-after-commit") {
        fault::Arm(fault::Fault::kill_after_commit);
        AddLayer(s, "killed", base);
    } else if (fault_name == "kill-in-plane-commit") {
        const Id plane = ManifestPlaneBindings(ProjectToJson(*s.doc->snapshot().project)).at(0).plane_id;
        fault::Arm(fault::Fault::kill_before_revision_row);
        s.store->Submit(*s.doc, Req("killed-plane", base), [&](Edit& e) {
            s.store->WritePlane(e, plane, Synthetic(ChannelFormat::L8, 2048, 2048, 51));
        });
    } else {
        std::fprintf(stderr, "unknown fault %s\n", fault_name.c_str());
        return 2;
    }
    std::fprintf(stderr, "the fault hook did not terminate the process\n");
    return 1;
}

// ── Filter source observations (decision 362): structure only ───────────────────────────────

/// A structurally valid `filter_source_observations` namespace for project `uuid`, every key its
/// body's hash. `edit_descriptors` changes the two descriptors and `edit_entry` the entry before
/// their keys (and the entry's context hash) are computed. Placeholder values, no reference record.
json::Value Observations(const std::string& uuid,
                         const std::function<void(json::Object& host, json::Object& filter)>& edit_descriptors = {},
                         const std::function<void(json::Object& entry)>& edit_entry = {}) {
    const auto descriptor = [](const char* role, json::Object parameters) {
        return json::Object{{"schema", std::string(kObservationDescriptorSchema)},
                            {"role", std::string(role)},
                            {"resource_id", json::Object{{"url", std::string("resource://test/") + role + "?version=1"},
                                                         {"context", std::string("test")},
                                                         {"name", std::string(role)},
                                                         {"version", std::string("1")}}},
                            {"parameters", std::move(parameters)}};
    };
    json::Object host = descriptor("host", {{"amount", 0.5}});
    json::Object filter = descriptor("filter", {{"radius", 2.0}, {"zero", 0.0}});
    if (edit_descriptors) edit_descriptors(host, filter);
    const std::string hostKey = ObservationKey(host);
    const std::string filterKey = ObservationKey(filter);
    const auto reference = [](const std::string& key, json::Object params) {
        ProceduralRef ref;
        ref.asset = ObservationPin(key);
        ref.params = std::move(params);
        ref.extra = {{"x-kept", std::string("an unknown key the manifest keeps")}};
        return ProceduralRefToJson(ref);
    };
    const std::string mesh = Sha256Hex("mesh bytes");
    // The historical projection: the canonical manifest of a real project with that mesh.
    Project observed = BaseProject();
    MeshReference reference_mesh;
    reference_mesh.resource = mesh;
    observed.mesh = reference_mesh;
    json::Object context{
        {"schema", std::string(kObservationContextSchema)},
        {"project", ProjectToJson(observed)},
        {"store_uuid", uuid},
        {"resources", json::Array{json::Object{{"binding_path", std::string("/mesh/resource")},
                                               {"kind", std::string("mesh")},
                                               {"identity", mesh},
                                               {"mime", std::string("model/obj")},
                                               {"sha256", mesh},
                                               {"size_bytes", 10}}}}};
    json::Object entry{
        {"schema", std::string(kObservationEntrySchema)},
        {"project_uuid", uuid},
        {"role", std::string("filter")},
        {"host_descriptor", hostKey},
        {"filter_descriptor", filterKey},
        {"binding", json::Object{{"texture_set", 1}, {"stack", 2}, {"host_uid", 10}, {"filter_uid", 11},
                                 {"node_stack", std::string("Content")}, {"effect_index", 0},
                                 {"host_channel", std::string("User0")},
                                 {"host_reference", reference(hostKey, {{"amount", 0.5}})},
                                 {"filter_reference", reference(filterKey, {{"radius", 2.0}})}}},
        {"context", context},
        {"capture", json::Object{{"recorder", std::string("test")}, {"envelope_id", std::string("test")},
                                 {"painter_build_id", std::string("test")}, {"recipe_sha256", Sha256Hex("recipe")},
                                 {"resource_query", std::string("test")},
                                 {"authored_inputs", json::Array{json::Object{{"input_id", std::string("plane")},
                                                                              {"sha256", Sha256Hex("plane")}}}},
                                 {"receipts", json::Array{json::Object{{"condition", std::string("same_session")},
                                                                       {"sha256", Sha256Hex("r1")}},
                                                          json::Object{{"condition", std::string("after_save_reopen")},
                                                                       {"sha256", Sha256Hex("r2")}}}}}},
        {"observations", json::Object{{"parameters", filter.at("parameters")},
                                      {"resource_id", filter.at("resource_id")},
                                      {"image_outputs", json::Array{}}}}};
    if (edit_entry) edit_entry(entry);
    entry["context_sha256"] = ObservationKey(entry.at("context"));
    const std::string entryKey = ObservationKey(entry);
    return json::Object{{"schema", std::string(kFilterObservationsSchema)},
                        {"descriptors", json::Object{{hostKey, host}, {filterKey, filter}}},
                        {"entries", json::Object{{entryKey, entry}}},
                        {"host_bindings", json::Object{{"10", json::Object{{"channel", std::string("User0")},
                                                                            {"descriptor", hostKey}}}}},
                        {"bindings", json::Object{{"11", entryKey}}}};
}

json::Object& At(json::Value& value, const std::string& key) { return std::get<json::Object>(std::get<json::Object>(value.data).at(key).data); }

/// `space` with one more entry that no binding names (a historical entry): a copy of its entry with
/// a distinct context (a kept unknown key in the projection), changed by `edit` before its context
/// hash and key are recomputed.
json::Value WithHistorical(json::Value space, const std::function<void(json::Value& space, json::Object& entry)>& edit = {}) {
    json::Object& entries = At(space, "entries");
    json::Object historical = std::get<json::Object>(entries.begin()->second.data);
    std::get<json::Object>(std::get<json::Object>(historical.at("context").data).at("project").data)["x-history"] =
        std::string("an older context");
    if (edit) edit(space, historical);
    historical["context_sha256"] = ObservationKey(historical.at("context"));
    At(space, "entries")[ObservationKey(historical)] = historical;
    return space;
}

void FilterObservations() {
    const std::string uuid = "11111111-2222-4333-8444-555555555555";
    const auto problem = [&](const json::Value& space) { return FilterObservationsProblem(space, uuid); };
    CHECK(problem(Observations(uuid)).empty());

    // Foreign, unknown members, recomputed keys.
    CHECK(Contains(FilterObservationsProblem(Observations(uuid), "another-project"), "project-private"));
    json::Value unknown = Observations(uuid);
    std::get<json::Object>(unknown.data)["extra"] = 1;
    CHECK(Contains(problem(unknown), "unknown member 'extra'"));
    json::Value rehashed = Observations(uuid);
    for (auto& [key, descriptor] : At(rehashed, "descriptors")) {
        std::get<json::Object>(descriptor.data)["parameters"] = json::Object{{"changed", 1}};
        break;
    }
    CHECK(Contains(problem(rehashed), "hashes to"));

    // Typed equality: a different zero sign between the observation and its descriptor refuses,
    // although both hashes are recomputed (json::Value's == would call them equal).
    const json::Value zeroSign = Observations(uuid, {}, [](json::Object& entry) {
        std::get<json::Object>(std::get<json::Object>(entry.at("observations").data).at("parameters").data)["zero"] = -0.0;
    });
    CHECK(Contains(problem(zeroSign), "differs from the Filter descriptor's parameters"));

    // A reference is the core codec's complete serialization; unknown keys survive, an asset-only
    // object or a mistyped member refuses.
    const auto filterReference = [](json::Object& entry) -> json::Object& {
        return std::get<json::Object>(std::get<json::Object>(entry.at("binding").data).at("filter_reference").data);
    };
    const json::Value assetOnly = Observations(uuid, {}, [&](json::Object& entry) {
        json::Object& reference = filterReference(entry);
        reference = json::Object{{"asset", reference.at("asset")}};
    });
    CHECK(Contains(problem(assetOnly), "filter_reference"));
    const json::Value mistyped =
        Observations(uuid, {}, [&](json::Object& entry) { filterReference(entry)["params"] = std::string("x"); });
    CHECK(Contains(problem(mistyped), "filter_reference"));
    const json::Value nullPreset =
        Observations(uuid, {}, [&](json::Object& entry) { filterReference(entry).erase("preset"); });
    CHECK(Contains(problem(nullPreset), "filter_reference"));

    // The stored context: no namespace inside its projection, and a census naming that projection's
    // own mesh (contradiction refused although both hashes are recomputed).
    const auto contextProject = [](json::Object& entry) -> json::Object& {
        return std::get<json::Object>(std::get<json::Object>(entry.at("context").data).at("project").data);
    };
    const json::Value nested = Observations(uuid, {}, [&](json::Object& entry) {
        contextProject(entry)[std::string(kFilterObservationsKey)] = json::Object{};
    });
    CHECK(Contains(problem(nested), "must exclude"));
    const json::Value contradiction = Observations(uuid, {}, [&](json::Object& entry) {
        std::get<json::Object>(contextProject(entry).at("mesh").data)["resource"] = Sha256Hex("other mesh");
    });
    CHECK(Contains(problem(contradiction), "mesh.resource"));
    // The projection is a complete historical manifest: a missing core member, another schema or a
    // non-canonical form refuses, although both hashes are recomputed; unknown keys are kept.
    const json::Value missingCore =
        Observations(uuid, {}, [&](json::Object& entry) { contextProject(entry).erase("texture_sets"); });
    CHECK(Contains(problem(missingCore), "context.project"));
    const json::Value otherSchema = Observations(
        uuid, {}, [&](json::Object& entry) { contextProject(entry)["schema"] = std::string("uzpainter/other/1"); });
    CHECK(Contains(problem(otherSchema), "context.project"));
    const json::Value keptExtra = Observations(
        uuid, {}, [&](json::Object& entry) { contextProject(entry)["x-future"] = std::string("kept"); });
    CHECK(problem(keptExtra).empty());

    // Decision 361's codec: a bool or an array parameter refuses, never coerced.
    for (const json::Value& bad : {json::Value(true), json::Value(json::Array{1, 2})}) {
        const json::Value coded =
            Observations(uuid, [&](json::Object&, json::Object& filter) { std::get<json::Object>(filter.at("parameters").data)["bad"] = bad; });
        CHECK(Contains(problem(coded), "expected an int64, finite double or string"));
    }

    // Links: a binding names its own entry and Filter UID; one context holds one entry.
    json::Value rebound = Observations(uuid);
    json::Object& bindings = At(rebound, "bindings");
    bindings["12"] = bindings.at("11");
    CHECK(Contains(problem(rebound), "bound to another Filter UID"));
    json::Value dangling = Observations(uuid);
    At(dangling, "bindings")["11"] = Sha256Hex("no entry");
    CHECK(Contains(problem(dangling), "names no entry"));
    json::Value twice = Observations(uuid);
    json::Value other = Observations(uuid, {}, [](json::Object& entry) {
        std::get<json::Object>(entry.at("observations").data)["image_outputs"] = json::Array{std::string("out")};
    });
    for (const auto& [key, entry] : At(other, "entries")) At(twice, "entries")[key] = entry;
    CHECK(Contains(problem(twice), "conflicting observations"));

    // A historical entry no binding names is still checked against its host binding: valid, it
    // passes (it need not be bound and its nodes need not be alive); a missing host binding or
    // another channel or descriptor refuses, although every key is recomputed.
    const auto hostBinding = [](json::Object& entry) -> json::Object& {
        return std::get<json::Object>(entry.at("binding").data);
    };
    CHECK(problem(WithHistorical(Observations(uuid))).empty());
    const json::Value missingHost =
        WithHistorical(Observations(uuid), [&](json::Value&, json::Object& entry) { hostBinding(entry)["host_uid"] = 99; });
    CHECK(Contains(problem(missingHost), "has no host binding"));
    const json::Value otherChannel = WithHistorical(Observations(uuid), [&](json::Value&, json::Object& entry) {
        hostBinding(entry)["host_channel"] = std::string("User1");
    });
    CHECK(Contains(problem(otherChannel), "disagrees with the entry's host channel or descriptor"));
    const json::Value otherDescriptor = WithHistorical(Observations(uuid), [&](json::Value& space, json::Object& entry) {
        json::Object descriptor = std::get<json::Object>(At(space, "descriptors").at(std::get<std::string>(entry.at("host_descriptor").data)).data);
        descriptor["parameters"] = json::Object{{"amount", 0.25}};
        const std::string key = ObservationKey(descriptor);
        At(space, "descriptors")[key] = descriptor;
        entry["host_descriptor"] = key;
        ProceduralRef reference = ProceduralRefFromJson(hostBinding(entry).at("host_reference"), "host_reference");
        reference.asset = ObservationPin(key);
        hostBinding(entry)["host_reference"] = ProceduralRefToJson(reference);
    });
    CHECK(Contains(problem(otherDescriptor), "disagrees with the entry's host channel or descriptor"));

    // The store: a stale entry (its UIDs name no node of the project) commits, saves and reopens;
    // a foreign one is refused at commit; the reserved family is never a snapshot.
    const fs::path path = CreateProject(WorkDir("filter-observations"));
    {
        Session s = OpenSession(path);
        const std::string own = s.store->project_uuid();
        const RequestOutcome foreign = s.store->Submit(*s.doc, Req("foreign", 0), [&](Edit& e) {
            e.project().extra[std::string(kFilterObservationsKey)] = Observations("another-project");
        });
        CHECK(foreign.result && foreign.result->status == ResultStatus::failed);
        CHECK(Contains(foreign.result->error, "project-private") && s.doc->revision() == 0);
        const RequestOutcome stale = s.store->Submit(*s.doc, Req("stale", 0), [&](Edit& e) {
            e.project().extra[std::string(kFilterObservationsKey)] = WithHistorical(Observations(own));
        });
        CHECK(Committed(stale) && s.doc->revision() == 1);
        const std::string reserved = "uzasset://observation/" + Sha256Hex("descriptor");
        const RequestOutcome snapshot = s.store->Submit(*s.doc, Req("snapshot", 1), [&](Edit& e) {
            s.store->RecordSnapshot(e, json::Object{{"asset", reserved}, {"version", std::string("1")}},
                                    PlaneImage{1, 1, ChannelFormat::L32F, std::string(4, '\0')});
        });
        CHECK(snapshot.result && snapshot.result->status == ResultStatus::failed);
        CHECK(Contains(snapshot.result->error, "reserved observation family") && s.doc->revision() == 1);
        SnapshotEntry entry;
        entry.signature = json::Object{{"asset", reserved}, {"version", std::string("1")}};
        entry.key = Sha256Hex(json::WriteCanonical(entry.signature));
        entry.project_uuid = own;
        CHECK(Contains(SnapshotProblem(entry, own), "reserved observation family"));
        CHECK(Committed(AddLayer(s, "after", 1)) && s.doc->revision() == 2);
    }
    {
        Session reopened = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
        CHECK(reopened.report.ok() && reopened.doc->revision() == 2);
        CHECK(ProjectFilterObservationsProblem(*reopened.doc->snapshot().project, reopened.store->project_uuid())
                  .empty());
        // The historical entry survives the save and reopen unchanged.
        const Project& kept = *reopened.doc->snapshot().project;
        json::Value space = kept.extra.at(std::string(kFilterObservationsKey));
        CHECK(json::WriteCanonical(space) == json::WriteCanonical(WithHistorical(Observations(reopened.store->project_uuid()))));
    }
    // An older revision whose namespace is corrupt (its manifest hash kept coherent): the current
    // revision still opens, and the full verification names the structural problem.
    {
        Container c = Container::Open(path);
        json::Value manifest = json::Parse(StoredManifest(c, 1));
        At(manifest, std::string(kFilterObservationsKey))["schema"] = std::string("uzpainter/other/1");
        const std::string text = json::WriteCanonical(manifest);
        Statement q(c, "UPDATE revision SET manifest = ?, manifest_sha256 = ? WHERE revision = 1");
        q.BindBlob(1, Compress(text)).Bind(2, Sha256Hex(text)).Run();
    }
    Session tampered = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
    CHECK(tampered.doc->revision() == 2 && tampered.report.corrupt.size() == 1);
    CHECK(!tampered.report.corrupt.empty() && tampered.report.corrupt[0].kind == "filter_observations" &&
          Contains(tampered.report.corrupt[0].detail, "schema"));
}

/// `project` with the binding of `plane` (a root paint layer's) set to `ref`, or removed.
Project WithBinding(Project project, Id plane, const std::optional<VersionRef>& ref) {
    for (Layer& layer : project.texture_sets[0].stacks[0].root_layers) {
        if (!layer.paint) continue;
        for (const auto& [channel, id] : layer.paint->planes) {
            if (id != plane) continue;
            auto& bindings = std::get<json::Object>(layer.paint->extra.at(std::string(kPlaneVersionsKey)).data);
            if (ref) {
                bindings[std::to_string(plane)] = ref->ToJson();
            } else {
                bindings.erase(std::to_string(plane));
            }
            return project;
        }
    }
    throw Failure{"plane " + std::to_string(plane) + " is not a root paint layer's"};
}

const InventoryPlane& PlaneOf(const ObservationInventory& inventory, Id plane) {
    for (const InventoryPlane& entry : inventory.planes) {
        if (entry.row.plane_id == plane) return entry;
    }
    throw Failure{"plane " + std::to_string(plane) + " is not in the census"};
}

void ObservationInventoryCensus() {
    const PlaneImage a0 = Synthetic(ChannelFormat::sRGB8, 2048, 1024, 70);
    const PlaneImage a1 = Synthetic(ChannelFormat::sRGB8, 2048, 1024, 71);
    const fs::path path = CreateProject(WorkDir("observation-inventory"));
    Session s = OpenSession(path);
    const std::string uuid = s.store->project_uuid();

    // One transaction rewrites its own staged version under the same id: the census follows the
    // bytes, and a copy of the project still bound to the first content refuses.
    PaintPlane a;
    std::string rewrittenSha;
    CHECK(Committed(Mutate(s, "paint", [&](Edit& e) {
        a = NewPaintPlane(s, e, "paint A", ChannelFormat::sRGB8, 2048, 1024);
        const VersionRef first = s.store->WritePlane(e, a.plane, a0);
        const Project firstCopy = e.project();
        const ObservationInventory staged = s.store->ReadObservationInventory(e.project());
        CHECK(PlaneOf(staged, a.plane).sha256 == Sha256Hex(a0.texels));
        const VersionRef second = s.store->WritePlane(e, a.plane, a1);
        CHECK(second.version_id == first.version_id && second.chunk_root != first.chunk_root);
        const ObservationInventory rewritten = s.store->ReadObservationInventory(e.project());
        rewrittenSha = rewritten.Sha256();
        CHECK(rewrittenSha != staged.Sha256() && PlaneOf(rewritten, a.plane).sha256 == Sha256Hex(a1.texels));
        const auto stale = EXPECT_THROW(StoreError, s.store->ReadObservationInventory(firstCopy));
        CHECK(stale.code() == StoreError::Code::corrupt && Contains(stale.what(), "staged version"));
    })));
    // The committed census equals the staged one: created_revision is the only row field left out.
    const ObservationInventory committed = s.store->ReadObservationInventory(*s.doc->snapshot().project);
    CHECK(committed.Sha256() == rewrittenSha && PlaneOf(committed, a.plane).row.created_revision == 1);
    CHECK(!Contains(json::WriteCanonical(committed.ToJson()), "created_revision"));

    // A zero chunk has no row and reads as zero bytes; two snapshot entries are both enumerated.
    PlaneImage sparse = a0;
    for (int r = 0; r < 1024; ++r) {
        std::fill_n(sparse.texels.begin() + (static_cast<std::ptrdiff_t>(r) * 2048 + 1024) * 3, 1024 * 3, '\0');
    }
    PaintPlane b;
    CHECK(Committed(Mutate(s, "sparse", [&](Edit& e) {
        b = NewPaintPlane(s, e, "paint B", ChannelFormat::sRGB8, 2048, 1024);
        s.store->WritePlane(e, b.plane, sparse);
        for (const std::int64_t toggle : {0, 1}) {
            s.store->RecordSnapshot(e, json::Object{{"asset", std::string("uzasset://test/host@1")},
                                                    {"params", json::Object{{"toggle", toggle}}}},
                                    PlaneImage{2, 2, ChannelFormat::L32F, std::string(16, static_cast<char>(toggle))});
        }
    })));
    const Project current = *s.doc->snapshot().project;
    const ObservationInventory census = s.store->ReadObservationInventory(current);
    CHECK(PlaneOf(census, b.plane).chunks.size() == 1 && PlaneOf(census, b.plane).sha256 == Sha256Hex(sparse.texels));
    CHECK(PlaneOf(census, b.plane).byte_count == static_cast<std::int64_t>(sparse.texels.size()));
    CHECK(census.snapshots.size() == 2 && census.planes.size() == 4);

    // Hand-built staged state through the unlocked core: a version the store does not hold.
    Container& c = s.store->container();
    std::vector<ChunkRow> chunks;
    std::map<std::string, std::string, std::less<>> bytes;
    for (int x = 0; x < 2; ++x) {
        const std::string chunk = ChunkOf(a0, x, 0);
        chunks.push_back(ChunkRow{x, 0, Sha256Hex(chunk)});
        bytes[Sha256Hex(chunk)] = chunk;
    }
    const std::string root = ChunkRoot(chunks);
    const auto census_of = [&](const StagedVersion& version, const std::string& bound) {
        PendingPlanes pending;
        pending.versions[9999] = version;
        return InventoryIn(c, pending, PendingContent{}, WithBinding(current, a.plane, VersionRef{9999, bound}));
    };
    const StagedVersion good{a.plane, chunks, bytes, root};
    CHECK(PlaneOf(census_of(good, root), a.plane).sha256 == Sha256Hex(a0.texels));
    StagedVersion altered = good;
    altered.bytes[chunks[1].sha256][5] = static_cast<char>(altered.bytes[chunks[1].sha256][5] ^ 0x01);
    CHECK(Contains(EXPECT_THROW(StoreError, census_of(altered, root)).what(), "staged bytes do not hash"));
    StagedVersion otherRoot = good;
    otherRoot.chunk_root = Sha256Hex("other");
    CHECK(EXPECT_THROW(StoreError, census_of(otherRoot, root)).code() == StoreError::Code::corrupt);
    StagedVersion wrongRoot = good;
    wrongRoot.chunk_root = Sha256Hex("wrong");
    CHECK(Contains(EXPECT_THROW(StoreError, census_of(wrongRoot, wrongRoot.chunk_root)).what(),
                   "do not hash to the bound chunk_root"));
    StagedVersion missing = good;
    missing.bytes.erase(chunks[1].sha256);
    CHECK(EXPECT_THROW(StoreError, census_of(missing, root)).code() == StoreError::Code::missing_resource);
    StagedVersion foreign = good;
    foreign.plane_id = b.plane;
    CHECK(EXPECT_THROW(StoreError, census_of(foreign, root)).code() == StoreError::Code::conflict);
    const auto unbound = EXPECT_THROW(StoreError, InventoryIn(c, PendingPlanes{}, PendingContent{},
                                                              WithBinding(current, a.plane, std::nullopt)));
    CHECK(unbound.code() == StoreError::Code::conflict && Contains(unbound.what(), "not bound"));

    // A staged row is checked against its holder before any size is used: another id, set, stack
    // or channel, a size outside 1..kMaxPlaneEdge (no allocation of an oversized plane), another
    // chunk size or a UV tile the set lacks are refused. A snapshot plane's row names no set, stack,
    // channel or UV tile.
    const PlaneRow stored = *ReadPlaneRow(c, a.plane);
    const auto rowCensus = [&](const PlaneRow& row) {
        PendingPlanes pending;
        pending.planes[a.plane] = row;
        return InventoryIn(c, pending, PendingContent{}, current);
    };
    CHECK(PlaneOf(rowCensus(stored), a.plane).sha256 == PlaneOf(census, a.plane).sha256);
    const std::vector<std::function<void(PlaneRow&)>> badRows = {
        [&](PlaneRow& r) { r.plane_id = b.plane; },
        [&](PlaneRow& r) { r.set_id = 999; },
        [&](PlaneRow& r) { r.stack_id = 999; },
        [&](PlaneRow& r) { r.channel = std::nullopt; },
        [&](PlaneRow& r) { r.width = kMaxPlaneEdge + 1; },
        [&](PlaneRow& r) { r.height = 0; },
        [&](PlaneRow& r) { r.chunk_size = 512; },
        [&](PlaneRow& r) { r.tile_u = 1; },
        [&](PlaneRow& r) { r.tile_u = std::numeric_limits<int>::max(); },
        [&](PlaneRow& r) { r.tile_u = std::numeric_limits<int>::min(); },
        [&](PlaneRow& r) { r.tile_v = std::numeric_limits<int>::max(); },
        [&](PlaneRow& r) { r.tile_v = std::numeric_limits<int>::min(); },
    };
    for (const auto& damage : badRows) {
        PlaneRow row = stored;
        damage(row);
        CHECK(EXPECT_THROW(StoreError, rowCensus(row)).code() == StoreError::Code::corrupt);
    }
    Id snapshotPlane = kNoId;
    for (const SnapshotEntry& entry : ProjectSnapshots(current)) snapshotPlane = entry.plane_id;
    PlaneRow snapshotRow = *ReadPlaneRow(c, snapshotPlane);
    snapshotRow.set_id = kSet;
    PendingPlanes withSnapshotRow;
    withSnapshotRow.planes[snapshotPlane] = snapshotRow;
    CHECK(EXPECT_THROW(StoreError, InventoryIn(c, withSnapshotRow, PendingContent{}, current)).code() ==
          StoreError::Code::corrupt);

    // The uuid is the container's, never an argument; a signed zero survives the canonical round
    // trip, which Value equality alone would not distinguish.
    CHECK(census.project_uuid == uuid && c.Meta("project_uuid") == uuid);
    Project signedZero = current;
    signedZero.extra["inventory_signed_zero"] = json::Value(-0.0);
    CHECK(InventoryIn(c, PendingPlanes{}, PendingContent{}, signedZero).planes.size() == 4);
    CHECK(json::Value(-0.0) == json::Value(0.0) &&
          json::WriteCanonical(json::Value(-0.0)) != json::WriteCanonical(json::Value(0.0)));

    // Resources: staged bytes re-hashed, and every record's MIME type and size checked.
    const std::string resource = Noise(300, 72);
    const std::string resourceSha = Sha256Hex(resource);
    Project withResource = current;
    withResource.resources[resourceSha] = {Meta(withResource.AllocateId(), "r.png", resource.size())};
    PendingContent content;
    content.blobs[resourceSha] = PendingContent::Bytes{resource, "image/png"};
    CHECK(InventoryIn(c, PendingPlanes{}, content, withResource).resources.size() == 1);
    PendingContent corrupt = content;
    corrupt.blobs[resourceSha].bytes[0] = static_cast<char>(corrupt.blobs[resourceSha].bytes[0] ^ 0x01);
    CHECK(EXPECT_THROW(StoreError, InventoryIn(c, PendingPlanes{}, corrupt, withResource)).code() ==
          StoreError::Code::corrupt);
    CHECK(EXPECT_THROW(StoreError, InventoryIn(c, PendingPlanes{}, PendingContent{}, withResource)).code() ==
          StoreError::Code::missing_resource);
    PendingContent otherMime = content;
    otherMime.blobs[resourceSha].mime = "image/jpeg";
    CHECK(EXPECT_THROW(StoreError, InventoryIn(c, PendingPlanes{}, otherMime, withResource)).code() ==
          StoreError::Code::corrupt);

    // A commit extension runs under the store's mutex: the unlocked core runs there without a
    // deadlock and sees the committed rows. A rolled-back transaction leaves the census unchanged.
    std::string extensionSha;
    s.store->AddCommitExtension([&](Container& inner, const Snapshot& snapshot) {
        extensionSha = InventoryIn(inner, PendingPlanes{}, PendingContent{}, *snapshot.project).Sha256();
    });
    CHECK(Committed(AddLayer(s, "after", s.doc->revision())));
    const ObservationInventory afterLayer = s.store->ReadObservationInventory(*s.doc->snapshot().project);
    const std::string after = afterLayer.Sha256();
    CHECK(extensionSha == after);
    // The layer inserted on top moves the paint objects' positional paths (`root_layers[i]`), which
    // the census records; every plane's version and bytes are unchanged.
    CHECK(after != census.Sha256() && afterLayer.planes.size() == census.planes.size());
    for (const InventoryPlane& plane : census.planes) {
        const InventoryPlane& moved = PlaneOf(afterLayer, plane.row.plane_id);
        CHECK(moved.version == plane.version && moved.sha256 == plane.sha256 && moved.chunks == plane.chunks);
    }
    const RequestOutcome rolled = Mutate(s, "rolled", [&](Edit& e) {
        s.store->WritePlane(e, a.plane, a0);
        throw std::runtime_error("refused after staging");
    });
    CHECK(rolled.result && rolled.result->status == ResultStatus::failed);
    CHECK(s.store->ReadObservationInventory(*s.doc->snapshot().project).Sha256() == after);
    s.doc.reset();
    s.store.reset();

    // Reopen: the same census. Then stored corruption on copies of the file.
    {
        Session reopened = OpenSession(path);
        CHECK(reopened.store->ReadObservationInventory(*reopened.doc->snapshot().project).Sha256() == after);
    }
    const fs::path rowCopy = path.parent_path() / "row.uzp";
    const fs::path versionCopy = path.parent_path() / "version.uzp";
    fs::copy_file(path, rowCopy);
    fs::copy_file(path, versionCopy);
    VersionRef bRef;
    {
        Container tamper = Container::Open(rowCopy);
        bRef = BoundVersion(LoadManifest(StoredManifest(tamper, 2)), b.plane);
        tamper.Exec("DROP TRIGGER plane_chunk_immutable");
        Statement q(tamper, "UPDATE plane_chunk SET sha256 = ? WHERE version_id = ? AND chunk_x = 0 AND chunk_y = 0");
        q.Bind(1, Sha256Hex(ChunkOf(a1, 0, 0))).Bind(2, bRef.version_id).Run();
    }
    {
        Session tampered = OpenSession(rowCopy);
        const auto error = EXPECT_THROW(StoreError, tampered.store->ReadObservationInventory(*tampered.doc->snapshot().project));
        CHECK(error.code() == StoreError::Code::corrupt && Contains(error.what(), "plane " + std::to_string(b.plane)));
    }
    {
        Container tamper = Container::Open(versionCopy);
        tamper.Exec("PRAGMA foreign_keys = OFF");
        Statement q(tamper, "DELETE FROM plane_version WHERE version_id = ?");
        q.Bind(1, bRef.version_id).Run();
    }
    {
        Session tampered = OpenSession(versionCopy);
        const auto error = EXPECT_THROW(StoreError, tampered.store->ReadObservationInventory(*tampered.doc->snapshot().project));
        CHECK(error.code() == StoreError::Code::missing_resource && Contains(error.what(), "is not stored"));
    }
    // Stored rows with extreme UV tiles are refused before the UDIM is computed.
    for (const auto& [column, value] : {std::pair<const char*, std::int64_t>{"tile_u", std::numeric_limits<int>::max()},
                                        std::pair<const char*, std::int64_t>{"tile_v", std::numeric_limits<int>::min()}}) {
        const fs::path tileCopy = path.parent_path() / (std::string(column) + ".uzp");
        fs::copy_file(path, tileCopy);
        {
            Container tamper = Container::Open(tileCopy);
            tamper.Exec("DROP TRIGGER plane_immutable");
            Statement q(tamper, "UPDATE plane SET " + std::string(column) + " = ? WHERE plane_id = ?");
            q.Bind(1, value).Bind(2, static_cast<std::int64_t>(b.plane)).Run();
        }
        Session tampered = OpenSession(tileCopy);
        const auto error = EXPECT_THROW(StoreError, tampered.store->ReadObservationInventory(*tampered.doc->snapshot().project));
        CHECK(error.code() == StoreError::Code::corrupt && Contains(error.what(), "UDIM grid"));
    }
}

/// Decision 363: the V2 namespace's structural and historical check, on the authored fixture.
void FilterObservationsV2() {
    namespace fx = uzp::v2fixture;
    const auto O = [](json::Value& value) -> json::Object& { return std::get<json::Object>(value.data); };
    const auto A = [](json::Value& value) -> json::Array& { return std::get<json::Array>(value.data); };
    const auto expect = [](bool ok, const std::string& what) {
        if (!ok) throw Failure{what};
    };

    const std::string plane = fx::PlaneObj();
    const json::Object descriptor = fx::FilterDescriptor();
    fx::SceneIds ids;
    CreateOptions options;
    options.resources = {PendingContent::Bytes{plane, "model/obj"}};
    const fs::path path = CreateProject(WorkDir("filter-observations-v2"), options,
                                        fx::Scene(ObservationPin(ObservationKey(descriptor)), plane.size(), ids));
    Session s = OpenSession(path);
    const std::string uuid = s.store->project_uuid();
    // The host snapshot, an inactive variant (other parameters) and snapshots with the host's
    // parameters but incomplete /3 metadata or another output format.
    const json::Object host = fx::Signature(0.5);
    const json::Object inactive = fx::Signature(0.25);
    const json::Object typedOnly = fx::Signature(0.5, "f32", 1);
    const json::Object idOnly = fx::Signature(0.5, "f32", 2);
    const json::Object half = fx::Signature(0.5, "f16", 3);
    CHECK(Committed(Mutate(s, "snapshots", [&](Edit& e) {
        s.store->RecordSnapshot(e, host, fx::Raster(1), fx::Metadata(0.5));
        s.store->RecordSnapshot(e, inactive, fx::Raster(2), fx::Metadata(0.25));
        s.store->RecordSnapshot(e, typedOnly, fx::Raster(3), fx::Metadata(0.5, true, false));
        s.store->RecordSnapshot(e, idOnly, fx::Raster(4), fx::Metadata(0.5, false, true));
        s.store->RecordSnapshot(e, half, fx::Raster(5), fx::Metadata(0.5));
    })));
    const Project scene = *s.doc->snapshot().project;
    const json::Object context = fx::Context(*s.store, scene);
    const std::string hostKey = ObservationKey(host);
    const json::Object entry = fx::Entry(uuid, descriptor, context, scene, hostKey);
    const json::Object space = fx::Namespace(descriptor, {entry}, ids.filter);
    const std::string valid = FilterObservationsProblem(space, uuid);
    expect(valid.empty(), "a valid V2 namespace is refused: " + valid);
    expect(!FilterObservationsProblem(space, "6f1c2a3e-0000-4000-8000-0000000000ff").empty(), "a foreign V2 namespace passes");

    // It commits; a later edit of the current graph leaves it stale but committable; it reopens
    // under full verification.
    CHECK(Committed(Mutate(s, "observe", [&](Edit& e) { e.project().extra[std::string(kFilterObservationsKey)] = space; })));
    CHECK(Committed(Mutate(s, "stale", [&](Edit& e) { e.project().texture_sets[0].stacks[0].root_layers[0].name = "renamed"; })));
    s.doc.reset();
    s.store.reset();
    {
        Session reopened = OpenSession(path, OpenOptions{VerifyLevel::full, VersionPolicy::Current()});
        CHECK(reopened.report.ok());
        CHECK(ProjectFilterObservationsProblem(*reopened.doc->snapshot().project, uuid).empty());
    }

    // Each refusal names its reason; `reseal` recomputes the hashes an entry derives from its context.
    const auto refused = [&](const std::string& label, const std::string& reason,
                             const std::function<void(json::Object&)>& change, bool reseal = false) {
        json::Object changed = entry;
        change(changed);
        if (reseal) fx::Reseal(changed);
        const std::string problem = FilterObservationsProblem(fx::Namespace(descriptor, {changed}, ids.filter), uuid);
        expect(!problem.empty() && Contains(problem, reason), label + ": expected '" + reason + "', got '" + problem + "'");
    };
    const auto refusedSpace = [&](const std::string& label, const std::string& reason,
                                  const std::function<void(json::Object&)>& change) {
        json::Object changed = space;
        change(changed);
        const std::string problem = FilterObservationsProblem(changed, uuid);
        expect(!problem.empty() && Contains(problem, reason), label + ": expected '" + reason + "', got '" + problem + "'");
    };

    // Dispatch and closed namespace: a V2 body under /1 or an unknown schema is read as V1 and
    // refused; host bindings and host descriptors do not exist in V2.
    refusedSpace("V2 body under /1", "host_bindings", [](json::Object& n) { n["schema"] = std::string(kFilterObservationsSchema); });
    refusedSpace("unknown schema", "host_bindings", [](json::Object& n) { n["schema"] = std::string("uzpainter/other/9"); });
    refusedSpace("host bindings", "unknown member 'host_bindings'", [](json::Object& n) { n["host_bindings"] = json::Object{}; });
    refusedSpace("host descriptor", "expected filter", [&](json::Object& n) {
        json::Object hostDescriptor = descriptor;
        hostDescriptor["role"] = std::string("host");
        O(n["descriptors"])[ObservationKey(hostDescriptor)] = hostDescriptor;
    });
    refusedSpace("non-canonical UID key", "not a node UID", [&](json::Object& n) {
        n["bindings"] = json::Object{{"0" + std::to_string(ids.filter), ObservationKey(entry)}};
    });
    refusedSpace("conflicting observations", "same context", [&](json::Object& n) {
        json::Object other = entry;
        O(other["observations"])["image_outputs"] = json::Array{std::string("other")};
        O(n["entries"])[ObservationKey(other)] = other;
    });

    // Closed members and exact scalar types.
    refused("unknown member", "unknown member 'extra'", [](json::Object& e) { e["extra"] = std::int64_t{1}; });
    refused("missing member", "missing member 'capture'", [](json::Object& e) { e.erase("capture"); });
    refused("bool as integer", "expected an integer", [&](json::Object& e) { O(e["binding"])["effect_index"] = true; });
    refused("double as integer", "expected an integer",
            [&](json::Object& e) { O(e["binding"])["texture_set"] = static_cast<double>(ids.set); });
    refused("malformed hash", "lowercase SHA-256", [](json::Object& e) { e["context_sha256"] = std::string("ABC"); });
    refused("wrong role", "expected filter", [](json::Object& e) { e["role"] = std::string("host"); });
    refused("wrong initial Paint", "historical node", [&](json::Object& e) {
        O(e["binding"])["initial_paint_uid"] = static_cast<std::int64_t>(ids.host);
    });

    // The historical census must be the projection's exact census.
    const auto planes = [&](json::Object& e) -> json::Array& { return A(O(O(e["context"])["inventory"])["planes"]); };
    refused("missing plane", "does not cover", [&](json::Object& e) { planes(e).pop_back(); }, true);
    refused("wrong reference path", "references the plane", [&](json::Object& e) {
        O(A(O(planes(e)[0])["references"])[0])["path"] = std::string("elsewhere");
    }, true);
    refused("wrong version", "another version", [&](json::Object& e) {
        O(planes(e)[0])["version_id"] = std::get<std::int64_t>(O(planes(e)[0])["version_id"].data) + 1;
    }, true);
    refused("wrong byte count", "texel bytes", [&](json::Object& e) { O(planes(e)[0])["byte_count"] = std::int64_t{1}; }, true);
    refused("duplicate chunk", "not after", [&](json::Object& e) {
        json::Array& chunks = A(O(planes(e)[0])["chunks"]);
        chunks.push_back(chunks.front());
    }, true);
    refused("snapshot list without an inactive entry", "every retained snapshot", [&](json::Object& e) {
        json::Array& keys = A(O(O(e["context"])["inventory"])["snapshots"]);
        keys.erase(std::find(keys.begin(), keys.end(), json::Value(ObservationKey(inactive))));
    }, true);
    const auto resources = [&](json::Object& e) -> json::Array& { return A(O(O(e["context"])["inventory"])["resources"]); };
    refused("resource size", "MIME type or size", [&](json::Object& e) { O(resources(e)[0])["size"] = std::int64_t{1}; }, true);
    refused("resource records", "records", [&](json::Object& e) {
        O(A(O(resources(e)[0])["records"])[0])["name"] = std::string("other.obj");
    }, true);

    // The selected host snapshot: present, its plane, both /3 observations, the host's output and
    // parameters, one f32 raw channel; the host reference is the snapshot's pin.
    refused("absent signature", "names no snapshot",
            [&](json::Object& e) { O(e["host_snapshot"])["signature_sha256"] = Sha256Hex("absent"); });
    for (const auto& [label, signature, reason] :
         {std::tuple<const char*, const json::Object*, const char*>{"inactive snapshot", &inactive, "not the host's"},
          {"typed parameters only", &typedOnly, "(/3)"},
          {"observed ResourceID only", &idOnly, "(/3)"},
          {"f16 output", &half, "f32 channel"}}) {
        json::Object other;
        try {
            other = fx::Entry(uuid, descriptor, context, scene, ObservationKey(*signature));
        } catch (const std::exception& error) {
            throw Failure{std::string(label) + ": fixture: " + error.what()};
        }
        const std::string problem = FilterObservationsProblem(fx::Namespace(descriptor, {other}, ids.filter), uuid);
        expect(!problem.empty() && Contains(problem, reason), std::string(label) + ": got '" + problem + "'");
    }
    refused("host plane", "not the snapshot's plane", [&](json::Object& e) {
        O(e["host_snapshot"])["plane_id"] = std::get<std::int64_t>(O(e["host_snapshot"])["plane_id"].data) + 1;
    });
    refused("host observation pin", "historical reference",
            [&](json::Object& e) { O(O(e["binding"])["host_reference"])["asset"] = ObservationPin(ObservationKey(descriptor)); });

    // Capture /2: a historical H environment may be null (with its binding); F's may not; two
    // exports per kind in round order, repeated blobs allowed.
    const auto capture = [&](json::Object& e) -> json::Object& { return O(e["capture"]); };
    refused("H environment without binding", "both", [&](json::Object& e) {
        O(capture(e)["host"])["environment"] = fx::ArtifactRef("snapshot_environment", "environment");
    });
    refused("F environment missing", "expected an object", [&](json::Object& e) { O(capture(e)["filter"])["environment"] = json::Value(); });
    refused("one scalar export", "exactly 2", [&](json::Object& e) { A(O(capture(e)["host"])["scalar_exports"]).pop_back(); });
    refused("three RGB exports", "exactly 2", [&](json::Object& e) {
        json::Array& rgb = A(O(capture(e)["host"])["rgb_exports"]);
        rgb.push_back(rgb.front());
    });
    refused("swapped rounds", "same_session", [&](json::Object& e) {
        json::Array& rounds = A(O(capture(e)["filter"])["rounds"]);
        std::swap(rounds[0], rounds[1]);
    });

    // The native proof record must be self-consistent with this context; it is structure only.
    const auto proof = [&](json::Object& e) -> json::Object& { return O(O(capture(e)["migration"])["native_evidence"]); };
    for (const auto& [field, reason] : std::vector<std::pair<std::string, std::string>>{
             {"domain_sha256", "domain record"}, {"prospective_projection_sha256", "projection"},
             {"inventory_sha256", "inventory"}, {"signature_sha256", "host snapshot"}, {"chunk_root", "version"},
             {"raster_sha256", "raster"}, {"uploaded_sha256", "raster"}, {"final_output_sha256", "raster"}}) {
        refused("proof " + field, reason, [&, field = field](json::Object& e) { proof(e)[field] = Sha256Hex("other"); });
    }
    for (const auto& [field, value, reason] : std::vector<std::tuple<std::string, std::int64_t, std::string>>{
             {"plane_id", 999, "plane"}, {"version_id", 999, "version"}, {"sample_count", 1, "width x height"},
             {"nonfinite_count", 1, "expected zero"}, {"fixed_point_mismatches", 1, "expected zero"},
             {"upload_mismatches", 1, "expected zero"}, {"final_output_mismatches", 1, "expected zero"}}) {
        refused("proof " + field, reason, [&, field = field, value = value](json::Object& e) { proof(e)[field] = value; });
    }
    refused("proof uuid", "another project", [&](json::Object& e) { proof(e)["project_uuid"] = std::string("other"); });

    // The domain keeps the observed Filter's reference boundary: a preset, an image input (even one
    // naming the project's own mesh) or a parameter outside decision 361's codec is refused.
    const auto filterRef = [](Project& p) -> ProceduralRef& {
        return *p.texture_sets[0].stacks[0].root_layers[0].content_effects[0].procedural;
    };
    FrozenHostNodes nodes;
    Project withPreset = scene;
    filterRef(withPreset).preset = std::string("authored preset");
    expect(Contains(FrozenHostDomainProblem(withPreset, nodes), "no preset"), "a Filter preset is admitted");
    Project withInput = scene;
    filterRef(withInput).image_inputs["input"] = ResourceBinding{std::string(kFrozenHostPlaneMesh), std::nullopt, {}};
    expect(Contains(FrozenHostDomainProblem(withInput, nodes), "no image input"), "a Filter image input naming the mesh is admitted");
    Project withVector = scene;
    filterRef(withVector).params["vector"] = json::Array{1.0, 2.0};
    expect(Contains(FrozenHostDomainProblem(withVector, nodes), "decision 361"), "a vector Filter parameter is admitted");
    expect(FrozenHostDomainProblem(scene, nodes).empty(), "the authored scene is outside the domain");

    // Pure: texel hashes no stored bytes match still validate structurally (bytes are the live
    // census's to authenticate).
    json::Object unbacked = entry;
    const std::string arbitrary = Sha256Hex("no such texels");
    const std::int64_t hostPlane = std::get<std::int64_t>(O(unbacked["host_snapshot"])["plane_id"].data);
    for (json::Value& p : planes(unbacked)) {
        if (std::get<std::int64_t>(O(p)["plane_id"].data) == hostPlane) O(p)["sha256"] = arbitrary;
    }
    O(capture(unbacked)["migration"])["raster_sha256"] = arbitrary;
    for (const char* field : {"raster_sha256", "uploaded_sha256", "final_output_sha256"}) proof(unbacked)[field] = arbitrary;
    fx::Reseal(unbacked);
    const std::string pure = FilterObservationsProblem(fx::Namespace(descriptor, {unbacked}, ids.filter), uuid);
    expect(pure.empty(), "an unbacked census is refused structurally: " + pure);
}

int Run(const std::string& only) {
    const std::vector<std::pair<const char*, std::function<void()>>> cases = {
        {"schema_and_pragmas", SchemaAndPragmas},     // 2.2
        {"commit_atomicity", CommitAtomicity},        // 3.1
        {"disk_full", DiskFull},                      // 3.2
        {"corrupt_blob", CorruptBlob},                // 3.3
        {"corrupt_manifest", CorruptManifest},        // 3.3
        {"corrupt_structure", CorruptStructure},      // B9
        {"commit_then_die", CommitThenDie},           // 3.4
        {"unknown_key_rules", UnknownKeyRules},       // 3.5
        {"deduplication", Deduplication},             // 3.6
        {"versioning_newer_major", VersioningNewerMajor},  // 3.7
        {"versioning_older_minor", VersioningOlderMinor},  // 3.7
        {"non_portable_missing", NonPortableMissing},  // 3.8
        {"round_trip", RoundTrip},                     // 2.3-2.6
        {"planes_no_alias", PlanesNoAlias},                    // planes 3.1
        {"planes_copy_on_write", PlanesCopyOnWrite},           // planes 3.2
        {"planes_binding_resolution", PlanesBindingResolution},  // planes 3.3
        {"planes_empty_chunks", PlanesEmptyChunks},            // planes 3.4
        {"planes_native_formats", PlanesNativeFormats},        // planes 3.5
        {"planes_interrupted_commit", PlanesInterruptedCommit},  // planes 3.6
        {"planes_corruption", PlanesCorruption},               // planes 3.7
        {"planes_binding_rules", PlanesBindingRules},          // planes 2.1, 2.5, 2.7
        {"filter_observations", FilterObservations},           // decision 362, phase3.1 2.6g
        {"observation_inventory", ObservationInventoryCensus},  // decision 362 option 2, phase3.1 2.6j
        {"filter_observations_v2", FilterObservationsV2},     // decision 363, phase3.1 2.6j
    };
    int failed = 0;
    int ran = 0;
    for (const auto& [name, body] : cases) {
        if (!only.empty() && only != name) continue;
        ++ran;
        fault::Arm(fault::Fault::none);
        try {
            body();
            std::printf("PASS %s\n", name);
        } catch (const Failure& failure) {
            ++failed;
            std::printf("FAIL %s: %s\n", name, failure.message.c_str());
        } catch (const std::exception& error) {
            ++failed;
            std::printf("FAIL %s: unexpected exception: %s\n", name, error.what());
        }
        std::fflush(stdout);
    }
    std::printf("%d cases, %d failed\n", ran, failed);
    if (failed == 0) {
        std::error_code ec;
        fs::remove_all(fs::temp_directory_path() / ("uzp-store-tests-" + std::to_string(GetCurrentProcessId())), ec);
    }
    return failed == 0 && ran > 0 ? 0 : 1;
}

int Command(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    if (command == "run") return Run(argc > 2 ? argv[2] : "");
    if (command == "child" && argc == 4) return Child(argv[2], fs::path(argv[3]));
    std::fprintf(stderr, "usage: uzp-store-tests run [case] | child <fault> <file>\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return Command(argc, argv);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
    }
    return 3;
}
