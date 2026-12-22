#include "uv/cli.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "mesh/fbx_import.h"
#include "mesh/gltf_import.h"
#include "mesh/mesh_write.h"
#include "uv/unwrap.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::uv {

namespace {

using core::json::Object;
using core::json::Value;
namespace fs = std::filesystem;

constexpr int kOk = 0, kFailed = 1, kUsageError = 2;
constexpr int kPicture = 2048;
constexpr std::size_t kMostTriangles = 1'000'000;

constexpr const char* kUsage =
    "usage: UzPainter.exe uv unwrap <low.fbx|low.glb> --parts <parts.json> --out <dir>\n"
    "       UzPainter.exe uv check <mesh.fbx|mesh.glb> [--parts <parts.json>]\n";

struct UsageError {
    std::string message;
};

// Arguments are UTF-8 (src/main.cpp); a narrow `fs::path` would read them in the ANSI code page.
fs::path FromUtf8(std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); }
std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream bytes;
    if (file) bytes << file.rdbuf();
    if (!file) throw UvError("cannot read " + Utf8(path));
    return std::move(bytes).str();
}

/// Writes beside `path` and moves the whole file into place.
void Write(const fs::path& path, const std::string& bytes) {
    const fs::path partial = fs::path(path) += ".partial";
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!file.flush()) throw UvError("cannot write " + Utf8(partial));
    }
    std::error_code error;
    fs::rename(partial, path, error);
    if (error) {
        std::error_code ignored;
        fs::remove(partial, ignored);
        throw UvError("cannot write " + Utf8(path) + ": " + error.message());
    }
}

struct Source {
    std::string bytes;
    mesh::TexturingMesh mesh;
    bool fbx = false;
};

mesh::TexturingMesh FromFbx(const std::string& bytes) {
    mesh::TexturingMesh out;
    mesh::ImportFbx(bytes, out);
    return out;
}

mesh::TexturingMesh FromGltf(const std::string& bytes, const fs::path& folder) {
    mesh::TexturingMesh out;
    std::vector<mesh::ExternalFile> external;
    mesh::ImportGltf(bytes, [&](const std::string&, const fs::path& path) { return Read(folder / path); }, out, external);
    return out;
}

Source Load(const fs::path& path) {
    std::string extension = Utf8(path.extension());
    std::ranges::transform(extension, extension.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    if (extension != ".fbx" && extension != ".glb" && extension != ".gltf") throw UsageError{"the mesh must be an FBX or glTF file"};
    Source out;
    out.bytes = Read(path);
    out.fbx = extension == ".fbx";
    out.mesh = out.fbx ? FromFbx(out.bytes) : FromGltf(out.bytes, path.parent_path());
    if (out.mesh.TriangleCount() > kMostTriangles) throw UvError("the mesh has more than " + std::to_string(kMostTriangles) + " triangles");
    if (out.mesh.flags.ngons_triangulated > 0) throw UvError("the mesh has a face that is not a triangle");
    if (out.mesh.flags.skipped_non_surface_elements > 0) throw UvError("the mesh has points or lines without a surface");
    return out;
}

using FaceUv = std::vector<std::array<mesh::Float2, 3>>;

FaceUv UvOf(const mesh::TexturingMesh& mesh) {
    FaceUv out;
    for (const mesh::Object& object : mesh.objects) {
        for (const mesh::Triangle& t : object.triangles) {
            out.push_back({mesh.corners[t.corners[0]].uv0, mesh.corners[t.corners[1]].uv0, mesh.corners[t.corners[2]].uv0});
        }
    }
    return out;
}

/// `mesh` with each object's triangles gathered by material, as a GLB holds them.
void GatherByMaterial(mesh::TexturingMesh& mesh) {
    for (mesh::Object& object : mesh.objects) {
        std::ranges::stable_sort(object.triangles, {}, [&](const mesh::Triangle& t) { return mesh.corners[t.corners[0]].material; });
    }
}

/// Throws unless the file read back is `wanted`, corner by corner.
void Same(const mesh::TexturingMesh& read, const mesh::TexturingMesh& wanted, const char* format) {
    const auto differ = [&](const std::string& what) { throw UvError(std::string("the ") + format + " written differs from the mesh: " + what); };
    if (read.objects.size() != wanted.objects.size()) differ("its objects");
    for (std::size_t o = 0; o < read.objects.size(); ++o) {
        const mesh::Object &a = read.objects[o], &b = wanted.objects[o];
        if (a.name != b.name) differ("the name of object '" + b.name + "'");
        if (a.triangles.size() != b.triangles.size()) differ("the triangles of '" + b.name + "'");
        for (std::size_t t = 0; t < a.triangles.size(); ++t) {
            for (std::size_t k = 0; k < 3; ++k) {
                const mesh::Corner &p = read.corners[a.triangles[t].corners[k]], &q = wanted.corners[b.triangles[t].corners[k]];
                const std::string at = " of face " + std::to_string(t) + " of '" + b.name + "'";
                if (read.positions[p.position] != wanted.positions[q.position]) differ("a position" + at);
                if (p.uv0 != q.uv0) differ("a UV" + at);
                if (p.normal != q.normal) differ("a normal" + at);
                if (read.materials[p.material].name != wanted.materials[q.material].name) differ("the material" + at);
            }
        }
    }
}

struct Arguments {
    fs::path mesh;
    std::map<std::string, std::string> options;
};

Arguments Parse(const std::vector<std::string>& args, const std::vector<std::string>& known) {
    Arguments out;
    bool mesh = false;
    for (std::size_t i = 2; i < args.size(); ++i) {
        if (args[i].starts_with("--")) {
            if (std::ranges::find(known, args[i]) == known.end()) throw UsageError{"unknown option " + args[i]};
            if (i + 1 >= args.size()) throw UsageError{args[i] + " needs a value"};
            out.options[args[i]] = args[i + 1];
            ++i;
        } else if (mesh) {
            throw UsageError{"one mesh at a time"};
        } else {
            out.mesh = FromUtf8(args[i]);
            mesh = true;
        }
    }
    if (!mesh) throw UsageError{"no mesh given"};
    return out;
}

Object Describe(const Source& source, const fs::path& path) {
    return Object{{"file", Utf8(path.filename())},
                  {"sha256", core::Sha256Hex(source.bytes)},
                  {"objects", static_cast<std::int64_t>(source.mesh.objects.size())},
                  {"materials", static_cast<std::int64_t>(source.mesh.materials.size())},
                  {"positions", static_cast<std::int64_t>(source.mesh.positions.size())}};
}

int Finish(const Object& report, bool passed, std::FILE* out, std::FILE* err) {
    std::fprintf(out, "%s\n", core::json::WriteCanonical(report).c_str());
    if (passed) return kOk;
    for (const Value& check : std::get<core::json::Array>(report.at("checks").data)) {
        const Object& c = std::get<Object>(check.data);
        if (std::get<bool>(c.at("pass").data)) continue;
        std::fprintf(err, "uv: %s is %s, needs %s %s\n", std::get<std::string>(c.at("name").data).c_str(),
                     core::json::WriteCanonical(c.at("value")).c_str(), std::get<std::string>(c.at("needs").data).c_str(),
                     core::json::WriteCanonical(c.at("limit")).c_str());
    }
    return kFailed;
}

int RunUnwrap(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    const Arguments given = Parse(args, {"--parts", "--out"});
    if (!given.options.contains("--parts") || !given.options.contains("--out")) throw UsageError{"--parts and --out are needed"};
    const fs::path folder = FromUtf8(given.options.at("--out")), stem = given.mesh.stem();
    const fs::path fbx_path = folder / (fs::path(stem) += ".fbx"), glb_path = folder / (fs::path(stem) += ".glb");
    std::error_code error;
    for (const fs::path& path : {fbx_path, glb_path}) {
        if (fs::equivalent(path, given.mesh, error)) throw UvError("--out is the folder of the mesh: it would be replaced");
    }
    Source source = Load(given.mesh);
    const std::string parts_text = Read(FromUtf8(given.options.at("--parts")));
    const PartsFile parts = ReadPartsFile(parts_text);
    const SceneMesh scene = Scene(source.mesh, !source.fbx);
    const Unwrapped result = Unwrap(source.mesh, scene, parts, Workers());
    std::fprintf(err, "uv: %zu islands, unwrapped in %.1f s, packed in %.1f s\n", result.islands.size(),
                 result.unwrap_seconds, result.pack_seconds);

    // The new UV set takes the place of the file's first, and the tangents of the old one go.
    mesh::TexturingMesh mesh = source.mesh;
    std::size_t face = 0;
    for (const mesh::Object& object : mesh.objects) {
        for (const mesh::Triangle& t : object.triangles) {
            for (std::size_t k = 0; k < 3; ++k) mesh.corners[t.corners[k]].uv0 = result.uv[face][k];
            ++face;
        }
    }
    const std::string fbx = source.fbx ? mesh::ReplaceFbxUv(source.bytes, mesh) : mesh::WriteFbx(mesh);
    const std::string glb = mesh::WriteGlb(mesh);
    // What counts is what the files hold: both are read again, and the measures are of the FBX.
    const mesh::TexturingMesh read = FromFbx(fbx);
    Same(read, mesh, "FBX");
    GatherByMaterial(mesh);
    Same(FromGltf(glb, {}), mesh, "GLB");
    bool passed = false;
    Object report = Report(scene, UvOf(read), parts, result.islands, passed);
    report["schema"] = "uzpainter/uv-report/1";
    report["input"] = Describe(source, given.mesh);
    report["parts_file_sha256"] = core::Sha256Hex(parts_text);
    report["saved"] = passed;
    if (!passed) return Finish(report, passed, out, err);
    const std::string picture = LayoutPicture(result.uv, result.islands, kPicture);
    const auto output = [](const fs::path& path, const std::string& bytes) {
        return Object{{"file", Utf8(path.filename())}, {"sha256", core::Sha256Hex(bytes)}};
    };
    const fs::path picture_path = folder / "uv-layout.png";
    report["outputs"] = Object{{"fbx", output(fbx_path, fbx)}, {"glb", output(glb_path, glb)}, {"picture", output(picture_path, picture)}};
    fs::create_directories(folder);
    Write(fbx_path, fbx);
    Write(glb_path, glb);
    Write(picture_path, picture);
    Write(folder / "uv-report.json", core::json::WriteCanonical(report) + "\n");
    return Finish(report, passed, out, err);
}

int RunCheck(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    const Arguments given = Parse(args, {"--parts"});
    const Source source = Load(given.mesh);
    if (source.mesh.flags.corners_without_uv > 0) throw UvError("the mesh has faces without a UV");
    const SceneMesh scene = Scene(source.mesh, !source.fbx);
    PartsFile parts;
    std::vector<IslandRecord> islands;
    if (given.options.contains("--parts")) {
        parts = ReadPartsFile(Read(FromUtf8(given.options.at("--parts"))));
        islands = ConnectedParts(scene, parts);
    }
    bool passed = false;
    Object report = Report(scene, UvOf(source.mesh), parts, islands, passed);
    report["schema"] = "uzpainter/uv-report/1";
    report["input"] = Describe(source, given.mesh);
    return Finish(report, passed, out, err);
}

}  // namespace

bool IsUvCommand(std::string_view verb) { return verb == "uv"; }

int RunUvCommand(const std::vector<std::string>& args, std::FILE* out, std::FILE* err) {
    try {
        if (args.size() > 1 && args[1] == "unwrap") return RunUnwrap(args, out, err);
        if (args.size() > 1 && args[1] == "check") return RunCheck(args, out, err);
        throw UsageError{"uv needs unwrap or check"};
    } catch (const UsageError& e) {
        std::fprintf(err, "%s\n%s", e.message.c_str(), kUsage);
        return kUsageError;
    } catch (const std::exception& e) {
        std::fprintf(err, "uv: %s\n", e.what());
        return kFailed;
    }
}

}  // namespace uzp::uv
