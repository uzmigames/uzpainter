// `uzpainter_native.project`: create, open, close, the save modes, revert, the mesh reload, revisions and
// metadata over the project store (session.h).
//
// The store commits every call durably (09-project-file-format.md §4): `save` marks the current
// revision as a named checkpoint (`ProjectSaveMode.Full` also compacts the file), `needs_saving()`
// is "the current revision is not the last named checkpoint", and reopening a file gives its
// current revision. A project created from a mesh has no file path until `save_as`.
//
// `reload_mesh(path)` is one transaction (`mesh/reload.h`): the current mesh is re-derived from its
// stored bytes, the new file is imported and the texture sets are matched by material; the new
// mesh's bytes are stored with the commit. Texture sets the reload adds get the channels of the
// project's template, as `create` gives them. A refused reload commits nothing and raises its typed
// error.

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>

#include "evaluator/profile.h"
#include "evaluator/support.h"
#include "evaluator/templates.h"
#include "mesh/mesh_import.h"
#include "mesh/reload.h"
#include "python/bindings.h"
#include "python/edits.h"
#include "python/errors.h"
#include "python/recipe.h"

namespace uzp::python {

namespace {

enum class ProjectSaveMode { Incremental, Full };

store::SaveMode ModeOf(ProjectSaveMode mode) {
    return mode == ProjectSaveMode::Full ? store::SaveMode::full : store::SaveMode::incremental;
}

std::filesystem::path PathOf(const std::string& text) { return PathFromUtf8(text); }


struct Metadata {
    std::string context;
};

/// `reload_mesh`: see above. Returns the call's result (`returned["reload"]` is the report).
CallResult ReloadMesh(const std::string& mesh_file_path, std::optional<bool> import_cameras,
                      const std::map<std::string, std::string>& material_mapping) {
    if (Session::Get().TransactionOpen()) {
        throw ApiError("RuntimeError", "reload_mesh replaces the committed mesh: commit the open Transaction first");
    }
    const MeshReloadCall reload(mesh_file_path, import_cameras, material_mapping);
    CallResult result = Mutate("project.reload_mesh", reload.arguments(), [&](core::Edit& edit) { reload.Apply(edit); });
    reload.Finish();
    return result;
}

py::dict CheckpointsDict(const core::Checkpoints& c) {
    py::dict out;
    out["current"] = c.current;
    out["named"] = c.named ? py::object(py::int_(*c.named)) : py::none();
    out["previous"] = c.previous ? py::object(py::int_(*c.previous)) : py::none();
    return out;
}

}  // namespace

void BindProject(py::module_& m) {
    BindEnum<core::NormalMapFormat>(m, "NormalMapFormat");
    BindEnum<core::TangentSpace>(m, "TangentSpace");
    BindEnum<core::ProjectWorkflow>(m, "ProjectWorkflow");
    py::enum_<ProjectSaveMode>(m, "ProjectSaveMode")
        .value("Incremental", ProjectSaveMode::Incremental)
        .value("Full", ProjectSaveMode::Full);

    py::class_<CreateSettings> settings(m, "Settings", "The project settings `create` reads.");
    settings
        .def(py::init([](std::optional<core::NormalMapFormat> normal_map_format, std::optional<core::TangentSpace> tangent,
                         std::optional<core::ProjectWorkflow> workflow, std::optional<int> resolution,
                         std::optional<double> mesh_unit_scale, std::optional<bool> import_cameras,
                         std::optional<std::string> template_id, std::optional<std::string> ocio_config_hash,
                         std::optional<std::string> evaluator_profile) {
                 return CreateSettings{normal_map_format, tangent,        workflow,    resolution,
                                       mesh_unit_scale,   import_cameras, template_id, ocio_config_hash,
                                       evaluator_profile};
             }),
             py::arg("normal_map_format") = py::none(), py::arg("tangent_space_mode") = py::none(),
             py::arg("project_workflow") = py::none(), py::arg("default_texture_resolution") = py::none(),
             py::arg("mesh_unit_scale") = py::none(), py::arg("import_cameras") = py::none(),
             py::arg("template") = py::none(), py::arg("ocio_config_hash") = py::none(),
             py::arg("evaluator_profile") = py::none())
        .def_readwrite("normal_map_format", &CreateSettings::normal_map_format)
        .def_readwrite("tangent_space_mode", &CreateSettings::tangent_space)
        .def_readwrite("project_workflow", &CreateSettings::workflow)
        .def_readwrite("default_texture_resolution", &CreateSettings::default_texture_resolution)
        .def_readwrite("mesh_unit_scale", &CreateSettings::mesh_unit_scale)
        .def_readwrite("import_cameras", &CreateSettings::import_cameras)
        .def_readwrite("template", &CreateSettings::template_id,
                       "The id of an installed project template (`templates()`); None creates the project with "
                       "no template (\"default\"). The project records it: its base values are the backdrop of "
                       "every evaluation and export (decision 116).")
        .def_readwrite("ocio_config_hash", &CreateSettings::ocio_config_hash,
                       "The SHA-256 of the OCIO configuration to create the project under; None creates a Legacy "
                       "project. Only the reference program's shipped config is supported; any other hash raises "
                       "NotYetSupported before anything is created (decision 207).")
        .def_readwrite("evaluator_profile", &CreateSettings::evaluator_profile,
                       "The evaluator profile the project records (`evaluator_profiles()`); None = the current exact "
                       "one, or the one `run --evaluator-profile` names. 'uzp-production-1' paints what no "
                       "recording certifies by UzPainter's own rules and lists it in the export receipt (decision 433).");
    SealClass(settings);

    m.def("evaluator_profiles", [] { return evaluator::RegisteredProfiles(); },
          "The ids of the evaluator profiles this build evaluates.");
    m.def("evaluator_profile", [] { return Session::Get().ReadProject()->versions.evaluator_profile; },
          "The evaluator profile of the open project.");
    m.def(
        "set_evaluator_profile",
        [](const std::string& profile) {
            if (!evaluator::FindProfile(profile)) {
                throw core::ValueError("no evaluator profile '" + profile + "' is registered");
            }
            return ResultObject(Session::Get().Mutate(
                "project.set_evaluator_profile", core::json::Object{{"profile", profile}}, [&](core::Edit& edit) {
                    if (!evaluator::IsProductionProfile(profile)) {
                        // What only production paints would have no value under an exact profile.
                        const std::vector<evaluator::SupportGap> gaps = evaluator::UncertifiedNodes(edit.project());
                        if (!gaps.empty()) ThrowNotYetSupported(gaps.front().Describe());
                    }
                    edit.project().versions.evaluator_profile = profile;
                }));
        },
        py::arg("profile"),
        "Evaluates the open project with another registered profile from this revision on. Refused with "
        "NotYetSupported when it would leave the production profile while a node needs it.");

    m.def(
        "templates",
        [] {
            const evaluator::TemplateLibrary library =
                evaluator::TemplateLibrary::Load(evaluator::TemplateLibrary::DefaultDirectory());
            py::list out;
            for (const std::string& id : library.Ids()) {
                const evaluator::ProjectTemplate* t = library.Find(id);
                if (t == nullptr || t->channelDefaults) continue;
                py::dict entry;
                entry["id"] = t->id;
                entry["name"] = t->name;
                entry["painter_template"] = t->referenceTemplate ? py::object(py::str(*t->referenceTemplate)) : py::none();
                out.append(std::move(entry));
            }
            return out;
        },
        "The installed project templates: [{id, name, painter_template}], `painter_template` naming the shipped "
        "reference file a template reproduces (None for \"default\").");
    m.def("template", [] { return Session::Get().Current()->document->snapshot().project->settings.template_id; },
          "The id of the template the open project was created from.");

    m.def(
        "create",
        [](const std::string& mesh_file_path, std::optional<CreateSettings> settings) {
            py::gil_scoped_release release;
            Session::Get().Create(PathOf(mesh_file_path), settings.value_or(CreateSettings{}));
        },
        py::arg("mesh_file_path"), py::arg("settings") = py::none(),
        "Imports the mesh and creates a project with one texture set per material (untitled until save_as).");
    m.def(
        "open",
        [](const std::string& path) {
            py::gil_scoped_release release;
            Session::Get().Open(PathOf(path));
        },
        py::arg("project_file_path"));
    m.def("close", [] {
        py::gil_scoped_release release;
        Session::Get().Close();
    });
    m.def("is_open", [] { return Session::Get().IsOpen(); });
    m.def(
        "reload_mesh",
        [](const std::string& path, std::optional<bool> import_cameras,
           const std::map<std::string, std::string>& material_mapping) {
            return ResultObject(ReloadMesh(path, import_cameras, material_mapping));
        },
        py::arg("mesh_file_path"), py::arg("import_cameras") = py::none(),
        py::arg("material_mapping") = std::map<std::string, std::string>{},
        "Replaces the project's mesh, keeping the texture sets matched by material (one transaction); "
        "`material_mapping` accepts renames (current name -> new name). Returns the Result; "
        "`returned['reload']` is the report.");
    m.def(
        "save",
        [](ProjectSaveMode mode) {
            py::gil_scoped_release release;
            Session::Get().Save(ModeOf(mode));
        },
        py::arg("mode") = ProjectSaveMode::Incremental);
    m.def(
        "save_as",
        [](const std::string& path, ProjectSaveMode mode) {
            py::gil_scoped_release release;
            Session::Get().SaveAs(PathOf(path), ModeOf(mode));
        },
        py::arg("project_file_path"), py::arg("mode") = ProjectSaveMode::Incremental);
    m.def(
        "_save_as_replace",
        [](const std::string& path, ProjectSaveMode mode) {
            py::gil_scoped_release release;
            Session::Get().SaveAs(PathOf(path), ModeOf(mode), store::SaveTargetPolicy::replace_existing);
        },
        py::arg("project_file_path"), py::arg("mode") = ProjectSaveMode::Incremental,
        "Facade save_as: atomically replace a closed destination (recorded P23-A).");
    m.def(
        "save_as_copy",
        [](const std::string& path, ProjectSaveMode) {
            // A copy is always written compacted (VACUUM INTO): both modes give the smallest file.
            py::gil_scoped_release release;
            Session::Get().SaveAsCopy(PathOf(path));
        },
        py::arg("backup_file_path"), py::arg("mode") = ProjectSaveMode::Incremental);
    m.def(
        "revert",
        [](const py::object& target) {
            std::optional<std::int64_t> revision;
            std::string checkpoint;
            if (py::isinstance<py::int_>(target)) revision = target.cast<std::int64_t>();
            else checkpoint = target.cast<std::string>();
            py::gil_scoped_release release;
            return Session::Get().Revert(revision, checkpoint);
        },
        py::arg("target"),
        "Appends a revision whose content is that of `target`: a revision number or a checkpoint name.");
    m.def("revision", [] { return Session::Get().Revision(); }, "The current revision (the transaction's base inside a Transaction).");
    m.def("checkpoints", [] { return CheckpointsDict(Session::Get().Current()->document->checkpoints()); },
          "{'current', 'named', 'previous'} revisions.");
    m.def("needs_saving", [] { return Session::Get().Current()->document->NeedsSaving(); });
    m.def("file_path", []() -> py::object {
        const std::optional<std::filesystem::path> path = Session::Get().FilePath();
        return path ? py::object(py::str(Utf8(*path))) : py::none();
    });
    m.def(
        "absolute_file_path",
        []() -> py::object {
            const std::shared_ptr<OpenProject> project = Session::Get().Current();
            if (!project->untitled_dir.empty()) return py::none();
            return py::str(Utf8(project->project_source));
        },
        "The project's store file as an absolute path, resolved against the working directory when `open` "
        "or `save_as` ran (a bundle directory: the `.uzp` it was imported into; decision 118); None while "
        "untitled.");
    m.def("name", [] {
        // A project never saved is named "Untitled", as the reference program names it
        // (textureset-project-readback, both recordings; the `$project` export wildcard reads the
        // same name).
        const std::optional<std::filesystem::path> path = Session::Get().FilePath();
        return path ? Utf8(path->stem()) : std::string("Untitled");
    });
    m.def("get_uuid", [] {
        return py::module_::import("uuid").attr("UUID")(Session::Get().Current()->document->project_uuid());
    });
    m.def("last_imported_mesh_path", [] { return Session::Get().Current()->mesh_path; });
    m.def("_scene_bounding_box", [] {
        const auto open = Session::Get().Current();
        const auto project = Read();
        std::array<float, 3> center{}, dimensions{};
        {
            py::gil_scoped_release release;
            const mesh::ImportResult imported = mesh::RederiveMesh(
                *project, [open](const std::string& sha) { return open->store->ReadResource(sha); }, false);
            // the reference program reports scene coordinates before mesh_unit_scale (P22-B
            // mesh-unit-scale).
            std::array<double, 3> lo{}, hi{};
            bool any = false;
            for (const mesh::Object& object : imported.mesh.objects) {
                const mesh::Matrix4& t = object.transform;
                for (const mesh::Triangle& triangle : object.triangles) {
                    for (const std::uint32_t corner : triangle.corners) {
                        const mesh::Float3& p = imported.mesh.positions[imported.mesh.corners[corner].position];
                        for (size_t axis = 0; axis < 3; ++axis) {
                            const double value = static_cast<float>(t[axis] * double(p.x) + t[4 + axis] * double(p.y) +
                                                                    t[8 + axis] * double(p.z) + t[12 + axis]);
                            lo[axis] = any ? std::min(lo[axis], value) : value;
                            hi[axis] = any ? std::max(hi[axis], value) : value;
                        }
                        any = true;
                    }
                }
            }
            if (!any) throw core::ValueError("the mesh has no triangle: it has no bounding box");
            for (size_t axis = 0; axis < 3; ++axis) {
                center[axis] = static_cast<float>((lo[axis] + hi[axis]) * 0.5);
                dimensions[axis] = static_cast<float>(hi[axis] - lo[axis]);
            }
        }
        const float radius = *std::max_element(dimensions.begin(), dimensions.end()) * 0.5f;
        return py::make_tuple(center, dimensions, radius);
    }, "Scene bounds from the project's stored mesh resources, before mesh_unit_scale.");
    m.def(
        "dump_recipe",
        [] {
            core::json::Object dump;
            {
                py::gil_scoped_release release;
                dump = DumpCurrentRecipe();
            }
            return FromJson(core::json::Value(std::move(dump)));
        },
        "The recipe dump of the current revision (decision 122): {schema, revision, evaluator_profile, "
        "compat_profile, app_version, resource_hashes, recipe, rebuild, digest}. `recipe` is every "
        "output-determining field and `digest` the SHA-256 of its canonical JSON; `rebuild` holds what only a "
        "rebuild needs. Inside a Transaction it describes the committed revision.");
    m.def(
        "rebuild_from_recipe",
        [](const py::object& recipe, const std::string& resources_dir) {
            core::json::Value dump;
            if (py::isinstance<py::str>(recipe)) {
                const std::filesystem::path path = PathOf(recipe.cast<std::string>());
                std::ifstream file(path, std::ios::binary);
                if (!file) ThrowProjectError("cannot read " + recipe.cast<std::string>());
                dump = core::json::Parse(std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()});
            } else {
                dump = ToJson(recipe);
            }
            py::gil_scoped_release release;
            Session::Get().Rebuild(dump, PathOf(resources_dir));
        },
        py::arg("recipe"), py::arg("resources_dir"),
        "Opens a new untitled project rebuilt from a recipe dump (a dict, or the path of its JSON file) and the "
        "resource files of `resources_dir` (named `<sha256>`, any extension), in one transaction. Its exports "
        "equal the original's, and its dump_recipe() digest is the recipe's.");

    py::class_<Metadata> metadata(m, "Metadata", "Project metadata of one context, saved with the project.");
    metadata.def(py::init([](std::string context) { return Metadata{std::move(context)}; }), py::arg("context"))
        .def("list",
             [](const Metadata& md) {
                 std::vector<std::string> keys;
                 const auto project = Read();
                 if (const auto it = project->metadata.find(md.context); it != project->metadata.end()) {
                     for (const auto& [key, value] : it->second) keys.push_back(key);
                 }
                 return keys;
             })
        .def("get",
             [](const Metadata& md, const std::string& key) -> py::object {
                 const auto project = Read();
                 const auto it = project->metadata.find(md.context);
                 if (it == project->metadata.end()) return py::none();
                 const auto value = it->second.find(key);
                 return value == it->second.end() ? py::none() : FromJson(value->second);
             })
        .def("set", [](const Metadata& md, const std::string& key, const py::object& value) {
            const core::json::Value json = ToJson(value);
            return Mutate("project.Metadata.set", core::json::Object{{"context", md.context}, {"key", key}, {"value", json}},
                          [&](core::Edit& edit) { edit.project().metadata[md.context][key] = json; });
        });
    SealClass(metadata);
}

}  // namespace uzp::python
