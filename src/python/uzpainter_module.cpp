// The `uzpainter_native` Python module (docs/architecture/10-python-api.md §1, §5, §7), compiled into
// UzPainter.exe and registered as a built-in module: PYBIND11_EMBEDDED_MODULE adds it to
// CPython's inittab when the executable starts, before the interpreter does, so
// `import uzpainter_native` never searches sys.path.
//
// Submodules carry the reference program's module names wherever a reference symbol exists
// (`project`, `textureset`, `layerstack`, `source`, `levels`, `resource`, `export`,
// `colormanagement`, `properties`, `logging`, `exception`, `application`, `event`, `baking`,
// `display`) plus the UzPainter-only `jobs`, `render` and `diagnostics`; each is also registered in
// `sys.modules`, so `import
// uzpainter_native.layerstack` works. The mutation contract and the thread rules are in session.h;
// `uzpainter_native._selftest` holds the boundary checks of the CPython stages of `selftest`
// (src/selftest/cpython_stages.cpp).

#include "python/assets3d_guard.h"
#include "python/bindings.h"
#include "python/errors.h"
#include "python/interpreter.h"

#include <pybind11/embed.h>

#include <stdexcept>
#include <string>

namespace py = pybind11;

namespace {

/// A UzPainter C++ exception type with its own Python exception class
/// (`uzpainter_native._selftest.BoundaryError`), registered through pybind11.
class BoundaryError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Number of values of a 1-D buffer of unsigned 16-bit integers that differ from `Ramp16()`;
/// a buffer of another shape or format raises ValueError.
size_t CountRampMismatches(const py::buffer& buffer) {
    const py::buffer_info info = buffer.request();
    const auto& ramp = uzp::python::Ramp16();
    if (info.ndim != 1 || info.itemsize != sizeof(uint16_t) ||
        info.format != py::format_descriptor<uint16_t>::format() ||
        static_cast<size_t>(info.shape[0]) != ramp.size() || info.strides[0] != 2) {
        throw std::invalid_argument("expected a contiguous 1-D buffer of 65536 unsigned 16-bit "
                                    "values (format 'H'), got format '" +
                                    info.format + "', ndim " + std::to_string(info.ndim));
    }
    const auto* values = static_cast<const uint16_t*>(info.ptr);
    size_t mismatches = 0;
    for (size_t i = 0; i < ramp.size(); ++i) mismatches += values[i] != ramp[i];
    return mismatches;
}

[[noreturn]] void ThrowCpp(const std::string& kind, const std::string& message) {
    if (kind == "invalid_argument") throw std::invalid_argument(message);
    if (kind == "out_of_range") throw std::out_of_range(message);
    if (kind == "runtime_error") throw std::runtime_error(message);
    if (kind == "boundary_error") throw BoundaryError(message);
    throw std::invalid_argument("unknown exception kind: " + kind);
}

/// The exception classes re-exported by `uzpainter_native` itself.
constexpr const char* kTopLevelErrors[] = {
    "ProjectError",       "ServiceNotFoundError", "ResourceNotFoundError", "EditionContextException",
    "UnsupportedInUzPainter", "NotYetSupported",  "UnsupportedProcedural", "BusyError",
    "StaleRevisionError", "AmbiguousNameError", "Assets3DProductionError",
};

}  // namespace

PYBIND11_EMBEDDED_MODULE(uzpainter_native, m) {
    m.doc() = "UzPainter's native Python API (compiled into UzPainter.exe).";
    py::object modules = py::module_::import("sys").attr("modules");
    const auto submodule = [&](const char* name, const char* doc) {
        py::module_ child = m.def_submodule(name, doc);
        modules[py::str(std::string("uzpainter_native.") + name)] = child;
        return child;
    };

    py::module_ exception = submodule("exception", "UzPainter's and the reference program's documented exception classes.");
    uzp::python::RegisterExceptions(exception);
    for (const char* name : kTopLevelErrors) m.attr(name) = exception.attr(name);

    uzp::python::BindCore(m);
    py::module_ colormanagement = submodule("colormanagement", "Colours and the project's colour management.");
    uzp::python::BindColor(colormanagement);
    py::module_ textureset = submodule("textureset", "Texture sets, stacks and channels.");
    uzp::python::BindTextureSet(textureset);
    py::module_ resource = submodule("resource", "Project resources.");
    uzp::python::BindResource(resource);
    py::module_ source = submodule("source", "Sources of fill layers and effects.");
    py::module_ levels = submodule("levels", "Levels parameters.");
    py::module_ layerstack = submodule("layerstack", "Layers, effects, masks, blending and name addressing.");
    uzp::python::BindLayerStack(layerstack, source, levels);
    py::module_ project = submodule("project", "Project lifecycle, saving, revisions and metadata.");
    uzp::python::BindProject(project);
    py::module_ export_module = submodule("export", "Texture export and its dry run.");
    py::module_ jobs = submodule("jobs", "Worker jobs.");
    uzp::python::BindExport(export_module, jobs);
    py::module_ surface = submodule("surface", "Tools over a mesh's surface: part masks and painted maps on another UV.");
    uzp::python::BindSurface(surface);
    uzp::python::BindMisc(m);

    // The Assets3D production guard's private entry points (decision 360, assets3d_guard.h).
    m.def(
        "_assets3d_install_production_policy",
        [](const std::string& policy_json) { uzp::python::assets3d::InstallPolicy(policy_json); },
        py::arg("policy_json"),
        "Install the one production policy of a run started with --assets3d-production-required.");
    m.def(
        "_assets3d_production_status",
        [] { return uzp::python::FromJson(uzp::python::assets3d::Status()); },
        "The guard state: uzpainter/assets3d-production-status/1.");

    py::module_ selftest = m.def_submodule(
        "_selftest", "Boundary checks of `UzPainter.exe selftest` (not a public API).");
    selftest.def(
        "ramp16",
        [] {
            const auto& ramp = uzp::python::Ramp16();
            return py::memoryview::from_buffer(ramp.data(), {static_cast<py::ssize_t>(ramp.size())},
                                               {static_cast<py::ssize_t>(sizeof(uint16_t))});
        },
        "A read-only memoryview (format 'H') of the C++ buffer holding 0..65535.");
    selftest.def("count_ramp16_mismatches", &CountRampMismatches, py::arg("buffer"),
                 "Values of a 65536-element 'H' buffer that differ from ramp16().");
    py::register_exception<BoundaryError>(selftest, "BoundaryError");
    selftest.def("throw_cpp", &ThrowCpp, py::arg("kind"), py::arg("message"),
                 "Throw the C++ exception `kind` (invalid_argument, out_of_range, runtime_error, "
                 "boundary_error) with `message`.");
}
