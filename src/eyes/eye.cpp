#include "eyes/eye.h"

#include <array>
#include <system_error>
#include <utility>

#include "export/png_writer.h"
#include "eyes/iris.h"
#include "eyes/white.h"
#include "uv/files.h"
#include "uzp_core/manifest/sha256.h"

namespace uzp::eyes {

namespace {

using core::json::Array;
using core::json::Object;
namespace fs = std::filesystem;

/// The maps are painted at twice their size and averaged.
constexpr std::size_t kOver = 2;
constexpr double kFullHeight = 0.03;  ///< the height that is 255 in the map, in half widths of the iris

double ToLinear(double v) { return v <= 0.04045 ? v / 12.92 : Pow((v + 0.055) / 1.055, 2.4); }
double ToPicture(double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * Pow(v, 1.0 / 2.4) - 0.055; }
std::uint16_t Byte(double v) { return static_cast<std::uint16_t>(Clip(v) * 255.0 + 0.5); }

struct Maps {
    exporter::PngImage colour, normal, orm, emissive;
    bool glows = false;
};

Maps Paint(const Settings& s, std::size_t size) {
    const std::size_t side = size * kOver, texels = side * side;
    const double scale = s.share * static_cast<double>(side) / 2.0;
    const Rings rings(s);
    const Warp warp(s);

    Sheet iris;
    iris.side = side;
    iris.scale = scale;
    iris.colour.assign(texels * 3, 0.0f);
    Ground ground;
    Plane hole, dark;
    for (Plane* plane : {&iris.x, &iris.y, &iris.high, &iris.cover, &ground.turns, &ground.depth, &ground.slow, &ground.middle, &ground.fine, &hole, &dark}) {
        plane->assign(texels, 0.0f);
    }
    {
        Random chance(static_cast<std::uint64_t>(s.seed), 1);
        const Spots wide(chance, 0.11), slow(chance, 0.04), middle(chance, 0.014), fine(chance, 0.004);
        ForRows(side, [&](std::size_t row) {
            const double v = (static_cast<double>(row) + 0.5) / static_cast<double>(side);
            for (std::size_t column = 0; column < side; ++column) {
                const std::size_t at = row * side + column;
                const double u = (static_cast<double>(column) + 0.5) / static_cast<double>(side);
                const double bend = 1.0 + 0.010 * wide.At(u, v) + 0.003 * slow.At(u, v);  // no edge of an eye is a true circle
                const double x = (u * 2.0 - 1.0) / s.share * bend, y = (1.0 - v * 2.0) / s.share * bend;
                iris.x[at] = static_cast<float>(x);
                iris.y[at] = static_cast<float>(y);
                ground.slow[at] = wide.At(u, v);
                ground.middle[at] = middle.At(u, v);
                ground.fine[at] = fine.At(u, v);
                if (Hypot(x, y) >= kOuter + 0.01) continue;
                const Rings::Spot spot = rings.Find(x, y);
                ground.turns[at] = static_cast<float>(spot.turns);
                ground.depth[at] = static_cast<float>(spot.depth);
            }
        });
    }
    PaintStrands(s, rings, ground, iris);
    FinishIris(s, rings, ground, iris, hole, dark);
    White white = PaintWhite(s, warp, side, scale);

    // How low a texel lies beside its neighbours darkens it.
    Plane around = iris.high;
    Blur(around, side, 1, 7.0 * static_cast<double>(side) / 2048.0);

    // Soft flesh over the strands leaves less relief: hard light on each one makes them fur.
    const auto relief = static_cast<float>(0.60 - 0.40 * s.tissue);
    // The seam: the white runs softly over the edge of the iris. `bed` is the height of the iris, `tall` of all.
    Plane seat(texels, 0.0f), bed(texels, 0.0f), tall(texels, 0.0f);
    Random chance(static_cast<std::uint64_t>(s.seed), 2);
    const Field seam24(chance, 24, 2), seam90(chance, 90, 2);
    ForRows(side, [&](std::size_t row) {
        for (std::size_t at = row * side; at < (row + 1) * side; ++at) {
            const double r = Hypot(iris.x[at], iris.y[at]);
            if (r < kOuter) {
                const double a = ground.turns[at], t = ground.depth[at];
                seat[at] = static_cast<float>(1.0 - Smooth(r + 0.008 * seam24(a, t) + 0.006 * seam90(a, t) + 0.008 * ground.middle[at], 0.925, 1.065));
            }
            bed[at] = hole[at] > 0.5f ? 0.0f : iris.high[at] * relief * (1.0f - dark[at]);
            tall[at] = bed[at] * seat[at] + white.relief[at] * 0.30f * (1.0f - seat[at]);
        }
    });
    Blur(tall, side, 1, 1.1 * static_cast<double>(side) / 2048.0);

    Maps maps;
    maps.glows = s.glow > 0.0;
    for (exporter::PngImage* image : {&maps.colour, &maps.normal, &maps.orm, &maps.emissive}) {
        image->width = image->height = static_cast<std::uint32_t>(size);
        image->channels = 3;
        image->bitDepth = 8;
        image->samples.assign(size * size * 3, 0);
    }
    ForRows(size, [&](std::size_t row) {
        for (std::size_t column = 0; column < size; ++column) {
            Rgb light, glow, up;
            double open = 0, rough = 0, height = 0;
            for (std::size_t k = 0; k < kOver * kOver; ++k) {
                const std::size_t r = row * kOver + k / kOver, c = column * kOver + k % kOver, at = r * side + c;
                const double in = seat[at];
                const std::array<double, 3> mixed{Clip(white.sheet.colour[at * 3] + (double{iris.colour[at * 3]} - white.sheet.colour[at * 3]) * in),
                                                  Clip(white.sheet.colour[at * 3 + 1] + (double{iris.colour[at * 3 + 1]} - white.sheet.colour[at * 3 + 1]) * in),
                                                  Clip(white.sheet.colour[at * 3 + 2] + (double{iris.colour[at * 3 + 2]} - white.sheet.colour[at * 3 + 2]) * in)};
                const Rgb linear{ToLinear(mixed[0]), ToLinear(mixed[1]), ToLinear(mixed[2])};
                light = light + linear * 0.25;
                if (maps.glows) glow = glow + linear * (0.25 * s.glow * (in * (1.0 - hole[at]) + 0.35 * (1.0 - in) * white.sheet.cover[at]));

                const std::size_t left = r * side + (c > 0 ? c - 1 : 0), right = r * side + std::min(c + 1, side - 1);
                const std::size_t above = (r > 0 ? r - 1 : 0) * side + c, below = std::min(r + 1, side - 1) * side + c;
                // The white is drawn together, so its slopes are steeper in the picture than on the ball.
                const double slope = 0.5 * scale * std::min(warp.Slope(Hypot(white.sheet.x[at], white.sheet.y[at])), 1.0);
                const double nx = (double{tall[left]} - tall[right]) * slope, ny = (double{tall[below]} - tall[above]) * slope;
                const double length = std::sqrt(nx * nx + ny * ny + 1.0);
                up = up + Rgb{nx / length, ny / length, 1.0 / length};

                open += 0.25 * (1.0 - in * Clip((double{around[at]} - iris.high[at]) * 26.0, 0.0, 0.55) * (1.0 - hole[at]));
                rough += 0.25 * (0.055 * in + white.rough[at] * (1.0 - in));
                height += 0.25 * Clip(bed[at] / kFullHeight) * in;
            }
            const double length = std::sqrt(up.r * up.r + up.g * up.g + up.b * up.b);
            const std::size_t at = (row * size + column) * 3;
            const auto put = [&](exporter::PngImage& image, double a, double b, double c) {
                image.samples[at] = Byte(a);
                image.samples[at + 1] = Byte(b);
                image.samples[at + 2] = Byte(c);
            };
            put(maps.colour, ToPicture(light.r), ToPicture(light.g), ToPicture(light.b));
            put(maps.normal, up.r / length * 0.5 + 0.5, up.g / length * 0.5 + 0.5, up.b / length * 0.5 + 0.5);
            put(maps.orm, open, rough, height);
            if (maps.glows) put(maps.emissive, ToPicture(glow.r), ToPicture(glow.g), ToPicture(glow.b));
        }
    });
    return maps;
}

}  // namespace

Object MakeEye(const EyeFiles& files) {
    if (files.size != 256 && files.size != 512 && files.size != 1024 && files.size != 2048) throw EyeError("--size can be 256, 512, 1024 or 2048");
    const std::string text = uv::ReadFile(files.settings);
    const Settings settings = ReadSettings(text);
    const Maps maps = Paint(settings, files.size);

    std::vector<std::pair<const char*, const exporter::PngImage*>> images{{"BaseColor", &maps.colour}, {"Normal", &maps.normal}, {"ORM", &maps.orm}};
    if (maps.glows) images.emplace_back("Emissive", &maps.emissive);
    std::vector<std::pair<std::string, std::string>> written;
    Array listed;
    for (const auto& [role, image] : images) {
        written.emplace_back(settings.name + "_" + role + ".png", exporter::EncodePngInBlocks(*image));
        listed.push_back(Object{{"file", written.back().first}, {"role", role}, {"sha256", core::Sha256Hex(written.back().second)}});
    }
    const Object report{{"schema", "uz/eye-report/1"},
                        {"name", settings.name},
                        {"settings_sha256", core::Sha256Hex(text)},
                        {"settings", Described(settings)},
                        {"size", static_cast<std::int64_t>(files.size)},
                        {"iris_texels", static_cast<std::int64_t>(settings.share * files.size)},
                        {"normal_green", "up"},
                        {"orm", Object{{"r", "occlusion"}, {"g", "roughness"}, {"b", "height"}}},
                        {"full_height", kFullHeight * settings.iris},
                        {"maps", std::move(listed)}};
    written.emplace_back(settings.name + "_eye-report.json", core::json::WriteCanonical(report) + "\n");
    for (const auto& [name, bytes] : written) {
        std::error_code ignored;
        if (fs::equivalent(files.out / name, files.settings, ignored)) throw EyeError(name + " would be written over the settings, which are only read");
    }
    fs::create_directories(files.out);
    for (const auto& [name, bytes] : written) uv::WriteFile(files.out / name, bytes);
    // The glow of an earlier run is no part of a set that does not glow.
    if (!maps.glows) fs::remove(files.out / (settings.name + "_Emissive.png"));
    return report;
}

}  // namespace uzp::eyes
