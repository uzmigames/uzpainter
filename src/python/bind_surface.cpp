// `uzpainter_native.surface`: the tools over a mesh's surface (`src/surface/SURFACE.md`). They work on
// files and need no project, no window and no GPU.

#include "python/bindings.h"
#include "python/errors.h"
#include "surface/surface.h"
#include "surface/tools.h"
#include "uv/files.h"
#include "uzp_core/types/errors.h"

namespace uzp::python {

namespace {

namespace fs = std::filesystem;

std::optional<fs::path> File(const std::optional<std::string>& path) {
    return path ? std::optional(PathFromUtf8(*path)) : std::nullopt;
}

/// The report of `run`, which works without the interpreter; what a tool refuses is a `ValueError`.
template <typename Run>
py::object Report(const Run& run) {
    core::json::Object report;
    try {
        py::gil_scoped_release release;
        report = run();
    } catch (const surface::SurfaceError& error) {
        throw core::ValueError(error.what());
    } catch (const uv::UvError& error) {
        throw core::ValueError(error.what());
    }
    return FromJson(report);
}

}  // namespace

void BindSurface(py::module_& m) {
    m.def(
        "part_masks",
        [](const std::string& mesh, const py::object& recipe, const std::string& out, const std::optional<std::string>& parts,
           const std::optional<std::string>& id_map, const std::optional<std::string>& material, std::uint32_t size, std::uint32_t padding,
           const std::optional<double>& unit_cm, const std::optional<std::string>& high, const std::optional<std::string>& maps,
           const std::optional<double>& high_unit_cm) {
            surface::MaskFiles files;
            files.mesh = PathFromUtf8(mesh);
            files.out = PathFromUtf8(out);
            files.parts = File(parts);
            files.id = File(id_map);
            files.high = File(high);
            files.maps = File(maps);
            files.high_unit_cm = high_unit_cm;
            files.material = material;
            files.unit_cm = unit_cm;
            files.size = size;
            files.padding = padding;
            const bool given = py::isinstance<py::dict>(recipe);
            const std::string text = given ? core::json::WriteCanonical(ToJson(recipe)) : recipe.cast<std::string>();
            return Report([&] {
                files.recipe = given ? text : uv::ReadFile(PathFromUtf8(text));
                return surface::MakeMasks(files);
            });
        },
        py::arg("mesh"), py::arg("recipe"), py::arg("out"), py::kw_only(), py::arg("parts") = py::none(), py::arg("id_map") = py::none(),
        py::arg("material") = py::none(), py::arg("size") = 4096, py::arg("padding") = 16, py::arg("unit_cm") = py::none(),
        py::arg("high") = py::none(), py::arg("maps") = py::none(), py::arg("high_unit_cm") = py::none(),
        "Computes the masks of `recipe` (a dict, or the path of its file) from the mesh file, the names of its parts, "
        "the `high` mesh it was made from and the folder `maps` of its baked maps, "
        "writes `<name>.png` each and `masks-report.json` in the folder `out`, and returns the report. "
        "`layerstack.sync_stack` takes the folder as `masks_dir`.");
    m.def(
        "transfer_maps",
        [](const std::string& mesh, const std::string& painted, const std::string& maps, const std::string& out,
           const std::optional<std::string>& normal_format, const std::optional<double>& within_cm,
           const std::optional<std::string>& material, const std::optional<std::string>& painted_material, std::uint32_t size,
           std::uint32_t padding, const std::optional<double>& unit_cm, const std::optional<double>& painted_unit_cm) {
            surface::TransferFiles files;
            files.to = PathFromUtf8(mesh);
            files.from = PathFromUtf8(painted);
            files.maps = PathFromUtf8(maps);
            files.out = PathFromUtf8(out);
            files.normal_format = normal_format;
            files.within_cm = within_cm;
            files.to_material = material;
            files.from_material = painted_material;
            files.size = size;
            files.padding = padding;
            files.to_unit_cm = unit_cm;
            files.from_unit_cm = painted_unit_cm;
            return Report([&] { return surface::TransferMaps(files); });
        },
        py::arg("mesh"), py::arg("painted"), py::arg("maps"), py::arg("out"), py::kw_only(), py::arg("normal_format") = py::none(),
        py::arg("within_cm") = py::none(), py::arg("material") = py::none(), py::arg("painted_material") = py::none(), py::arg("size") = 0,
        py::arg("padding") = 16, py::arg("unit_cm") = py::none(), py::arg("painted_unit_cm") = py::none(),
        "Writes the PNG files of the folder `maps`, painted on the mesh file `painted`, for the UVs of `mesh`, which is in the "
        "same place, with `transfer-report.json`, in the folder `out`, and returns the report. A normal map needs "
        "`normal_format`, 'opengl' or 'directx'.");
}

}  // namespace uzp::python
