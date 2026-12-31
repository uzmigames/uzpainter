// Production cases (decision 434, `src/bake/production_maps.h`). Included inside the native driver's
// namespace after the other cases; they use their helpers and fixtures. Expected values are
// analytic: a plane, a sphere of known radius, the bevelled cube's facets.

/// 16-bit code of `value`, as production maps hold it.
int MapCode(double value) { return static_cast<int>(std::floor(std::clamp(value, 0.0, 1.0) * 65535.0 + 0.5)); }

int CodeAt(const BakeResult& r, MeshMapUsage usage, std::size_t texel, std::size_t channel = 0) {
    const ProductionMap& map = r.production_maps.at(usage);
    return map.map.at(map.channels * texel + channel);
}

void CheckCode(int code, double expected, int tolerance = 1) {
    if (std::abs(code - MapCode(expected)) > tolerance) {
        throw Failure("code " + std::to_string(code) + ", expected " + std::to_string(MapCode(expected)) + " +- " +
                      std::to_string(tolerance));
    }
}

/// `request` as a production project's, every baker of these cases on, distances in centimetres.
BakeRequest ProductionRequest(BakeRequest request) {
    request.production = true;
    request.usages = {MeshMapUsage::Normal,    MeshMapUsage::AO,        MeshMapUsage::WorldSpaceNormal,
                      MeshMapUsage::Position,  MeshMapUsage::Curvature, MeshMapUsage::Thickness};
    request.project_bounds = BoundingBox{{-2.0f, -2.0f, -2.0f}, {2.0f, 2.0f, 4.0f}};
    request.position.normalization = PositionNormalization::BBox;
    request.position.scale = PositionNormalizationScale::FullScene;
    const float cm = static_cast<float>(request.scale_to_internal);
    request.curvature.secondary_rays = 8;
    request.curvature.relative_to_bounding_box = false;
    request.curvature.sampling_radius = 0.05f * cm;
    request.curvature.auto_min_max = false;
    request.thickness.secondary_rays = 16;
    request.thickness.relative_to_bounding_box = false;
    request.thickness.min_distance = 1e-5f * cm;
    request.thickness.max_distance = 1.0f * cm;
    request.thickness.distribution = Distribution::Uniform;
    request.thickness.spread_degrees = 30.0f;
    request.thickness.normalization = ThicknessNormalization::RelativeToRayDistances;
    return request;
}

/// The low surface point of texel (x, y) of the bevelled cube's face `f`, and that face's normal.
void LowCubePoint(std::uint32_t f, std::uint32_t x, std::uint32_t y, Vec3d& point, Vec3d& normal) {
    double s = 0, t = 0;
    IslandCoords(f, x, y, 1, 0, 0, s, t);
    const fixtures::CubeFace& c = fixtures::kCubeFaces[f];
    const auto at = [&](float a, float b, float d) { return a + 0.5 * (s + 1.0) * (b - a) + 0.5 * (t + 1.0) * (d - a); };
    point = {at(c.a.x, c.b.x, c.d.x), at(c.a.y, c.b.y, c.d.y), at(c.a.z, c.b.z, c.d.z)};
    normal = {c.n.x, c.n.y, c.n.z};
}

void CaseProductionPlane() {
    // A mesh in metres (100 cm a unit): a slab whose top is 0.5 cm over the low plane and whose bottom
    // is 25 cm below it. All distances are centimetres: 1 cm to the front and the back, a 5 cm
    // Curvature radius, 100 cm of Thickness.
    EmbreeBaker baker;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    const BakeMesh slab = fixtures::Merge("slab", {fixtures::Plane("top", -100, 100, -100, 100, 0.005f),
                                                   fixtures::Plane("bottom", -100, 100, -100, 100, -0.245f, true)});
    BakeRequest base = PlaneRequest(low);
    base.detail.low_as_high = false;
    base.scale_to_internal = 100.0;
    base.detail.max_height = base.detail.max_depth = 1.0f;
    base.high = {&slab};
    BakeRequest request = ProductionRequest(base);
    const BakeResult r = Bake(baker, request);
    CheckConservation(r);
    CHECK_EQ(r.texels.straight_hit, kCovered);
    CHECK_EQ(r.fallback_texels, 0u);
    CHECK(Near(r.production_record.curvature_radius, 0.05, 1e-7) && Near(r.production_record.thickness_max_distance, 1.0, 1e-6));
    for (std::size_t i = 0; i < kTexels; ++i) {
        if (!UnderPlaneUv(i)) {
            for (const auto& [usage, map] : r.production_maps) {
                for (std::size_t c = 0; c < map.channels; ++c) CHECK_EQ(CodeAt(r, usage, i, c), 0);
            }
            continue;
        }
        const double x = 4.0 * ((i % 64 + 0.5) / 64.0) - 2.0, y = 2.0 - 4.0 * ((i / 64 + 0.5) / 64.0);
        CheckCode(CodeAt(r, MeshMapUsage::Position, i, 0), (x + 2.0) / 4.0);
        CheckCode(CodeAt(r, MeshMapUsage::Position, i, 1), (y + 2.0) / 4.0);
        CheckCode(CodeAt(r, MeshMapUsage::Position, i, 2), 2.005 / 6.0);
        CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 0), 0.5);
        CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 1), 0.5);
        CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 2), 1.0);
        CheckCode(CodeAt(r, MeshMapUsage::Curvature, i), 0.5, 2);
        // The rays of a 15-degree half-angle meet the bottom between 25 and 25 / cos 15 cm away.
        const int thickness = CodeAt(r, MeshMapUsage::Thickness, i);
        CHECK(thickness > MapCode(0.25) && thickness < MapCode(0.25 / 0.96592));
    }
    // Spread 0 is one straight ray; without the bottom nothing is met: as thick as the maximum.
    request.usages = {MeshMapUsage::Thickness};
    request.thickness.spread_degrees = 0.0f;
    const BakeResult straight = Bake(baker, request);
    const BakeMesh top = fixtures::Plane("top", -100, 100, -100, 100, 0.005f);
    request.high = {&top};
    const BakeResult open = Bake(baker, request);
    for (std::size_t i = 0; i < kTexels; ++i) {
        if (!UnderPlaneUv(i)) continue;
        CheckCode(CodeAt(straight, MeshMapUsage::Thickness, i), 0.25, 2);
        CHECK_EQ(CodeAt(open, MeshMapUsage::Thickness, i), 65535);
    }
    // The sphere around the box, one axis in the three channels: z over the box's diagonal.
    request = ProductionRequest(base);
    request.usages = {MeshMapUsage::Position};
    request.position.mode = PositionMode::OneAxis;
    request.position.axis = PositionAxis::Z;
    request.position.normalization = PositionNormalization::BSphere;
    const BakeResult sphere = Bake(baker, request);
    const double diagonal = std::sqrt(16.0 + 16.0 + 36.0);
    for (std::size_t c = 0; c < 3; ++c) {
        CheckCode(CodeAt(sphere, MeshMapUsage::Position, 32 * 64 + 32, c), (0.005 - (1.0 - 0.5 * diagonal)) / diagonal);
    }
}

void CaseProductionSphere() {
    // A finely cut sphere of radius 0.5 at (0, 0, 0.5), low as high. A probe circle of radius 0.05
    // lies 0.5 - sqrt(0.25 - 0.0025) under the tangent plane, so k r = 0.10025; with bounds (-0.2,
    // 0.2) convex is 0.5 + 0.25063. Turned inside out it is concave: 0.5 - 0.25063. The straight
    // inward ray crosses the whole sphere: 1 of the 2 of the maximum.
    EmbreeBaker baker;
    const BakeMesh ball = fixtures::SphereOnGround(8, 128, 256);
    BakeMesh hollow = ball;
    for (std::size_t t = 0; t < hollow.indices.size(); t += 3) std::swap(hollow.indices[t + 1], hollow.indices[t + 2]);
    for (Float3& n : hollow.normals) n = {-n.x, -n.y, -n.z};
    const double bend = 2.0 * (0.5 - std::sqrt(0.25 - 0.0025)) / 0.05 / 0.2;
    for (const BakeMesh* mesh : {&ball, static_cast<const BakeMesh*>(&hollow)}) {
        const bool convex = mesh == &ball;
        BakeRequest request = ProductionRequest(SphereRequest(*mesh, 7));
        request.usages = {MeshMapUsage::Curvature, MeshMapUsage::WorldSpaceNormal, MeshMapUsage::Thickness};
        request.curvature.lower_bound = -0.2f;
        request.curvature.upper_bound = 0.2f;
        request.thickness.spread_degrees = 0.0f;
        request.thickness.max_distance = 2.0f;
        const BakeResult r = Bake(baker, request);
        CheckConservation(r);
        std::uint64_t checked = 0;
        for (std::size_t i = 0; i < std::size_t(r.width) * r.height; ++i) {
            const double u = (i % r.width + 0.5) / r.width;
            const double z = CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 2) / 65535.0 * 2.0 - 1.0;
            // The sphere's upper part, off its pole (thin triangles) and its contact with the ground.
            if (u < 0.52 || !IsHit(r.texel_class[i]) || std::abs(z) > 0.9 || (convex ? z : -z) < 0.0) continue;
            const double code = CodeAt(r, MeshMapUsage::Curvature, i) / 65535.0;
            CHECK(Near(code, convex ? 0.5 + 0.5 * bend : 0.5 - 0.5 * bend, 0.02));
            if (convex) CHECK(Near(CodeAt(r, MeshMapUsage::Thickness, i) / 65535.0, 0.5, 0.005));
            ++checked;
        }
        CHECK(checked > 1000);
        // Automatic bounds: one bound for the map, the texels' polarity kept.
        request.curvature.auto_min_max = true;
        const BakeResult automatic = Bake(baker, request);
        CHECK(automatic.production_record.curvature_bound >= 0.05 && automatic.production_record.curvature_bound <= 4.0);
        for (std::size_t i = 0; i < std::size_t(r.width) * r.height; ++i) {
            const int fixed = CodeAt(r, MeshMapUsage::Curvature, i), stretched = CodeAt(automatic, MeshMapUsage::Curvature, i);
            CHECK((fixed > 32768) == (stretched > 32768) || std::abs(fixed - 32768) < 8);
        }
    }
}

void CaseProductionBevel() {
    // The bevelled cube with highs at a rear distance of 0.04, which leaves the deep half of each
    // chamfer without a hit: hits hold the analytic surface, misses their neutral values, and the
    // dilation extends the hits outside the islands only.
    EmbreeBaker baker;
    Bevel fixture;
    BakeRequest request = ProductionRequest(fixture.Request(0.04f));
    request.common.dilation_width = 3;
    const BakeResult r = Bake(baker, request);
    CHECK(r.texels.centre_miss > 0);
    const std::size_t texels = std::size_t(kAtlasW) * kAtlasH;
    const std::array<std::uint16_t, 3> flat = NeutralNormalCodes(r.normal_format);
    const MapImage misses = MissImage(r);
    CHECK_EQ(misses.width, kAtlasW);
    std::uint64_t unbaked = 0, edges = 0, filled = 0;
    for (std::uint32_t y = 0; y < kAtlasH; ++y) {
        for (std::uint32_t x = 0; x < kAtlasW; ++x) {
            const std::size_t i = std::size_t(y) * kAtlasW + x;
            const auto cls = static_cast<TexelClass>(r.texel_class[i]);
            CHECK_EQ(misses.u8[i], cls == TexelClass::CentreMiss || cls == TexelClass::BackFaceHit ? 255 : 0);
            if (cls == TexelClass::Uncovered) {
                CHECK_EQ(misses.u8[i], 0);
                filled += r.extension[i];
                // A texel no pass reached keeps zero; one that was reached holds a unit normal.
                double length = 0.0;
                for (std::size_t c = 0; c < 3; ++c) {
                    const double n = CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, c) / 65535.0 * 2.0 - 1.0;
                    length += n * n;
                }
                if (r.extension[i]) CHECK(Near(length, 1.0, 1e-3));
                if (!r.extension[i]) CHECK_EQ(CodeAt(r, MeshMapUsage::Position, i, 0), 0);
                continue;
            }
            Vec3d point, normal;
            std::uint32_t mesh = 0;
            if (BevelHit(x, y, 0.04, point, normal, mesh)) {
                CHECK(IsHit(r.texel_class[i]));
                CheckCode(CodeAt(r, MeshMapUsage::Position, i, 0), (point.x + 2.0) / 4.0, 2);
                CheckCode(CodeAt(r, MeshMapUsage::Position, i, 1), (point.y + 2.0) / 4.0, 2);
                CheckCode(CodeAt(r, MeshMapUsage::Position, i, 2), (point.z + 2.0) / 6.0, 2);
                CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 0), 0.5 * normal.x + 0.5);
                CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 1), 0.5 * normal.y + 0.5);
                CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 2), 0.5 * normal.z + 0.5);
                if (mesh != 0) continue;
                // Flat more than the probe radius away from the bevel, convex within it.
                double s = 0, t = 0;
                for (std::uint32_t f = 0; f < 6; ++f) {
                    if (InIsland(f, x, y)) IslandCoords(f, x, y, 1, 0, 0, s, t);
                }
                const double edge = 1.0 - kBevel - std::max(std::abs(s), std::abs(t));
                const int curvature = CodeAt(r, MeshMapUsage::Curvature, i);
                if (edge > 0.051) CheckCode(curvature, 0.5, 2);
                if (std::abs(edge) < 0.03) {
                    CHECK(curvature > 32768 + 200);
                    ++edges;
                }
                continue;
            }
            ++unbaked;
            CHECK(!IsHit(r.texel_class[i]));
            for (std::uint32_t f = 0; f < 6; ++f) {
                if (!InIsland(f, x, y)) continue;
                LowCubePoint(f, x, y, point, normal);
                CheckCode(CodeAt(r, MeshMapUsage::Position, i, 0), (point.x + 2.0) / 4.0, 2);
                CheckCode(CodeAt(r, MeshMapUsage::Position, i, 2), (point.z + 2.0) / 6.0, 2);
                CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 0), 0.5 * normal.x + 0.5);
                CheckCode(CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, 2), 0.5 * normal.z + 0.5);
            }
            CHECK_EQ(CodeAt(r, MeshMapUsage::Curvature, i), 32768);
            CHECK_EQ(CodeAt(r, MeshMapUsage::Thickness, i), 0);
            CHECK_EQ(r.ao[i], 65535);
            for (std::size_t c = 0; c < 3; ++c) CHECK_EQ(r.normal[3 * i + c], flat[c]);
        }
    }
    CHECK_EQ(unbaked, r.fallback_texels);
    CHECK_EQ(filled, r.dilated_texels);
    CHECK(edges > 100 && filled > 0);
    // The rules touch what an exact bake refuses, never what it casts: Normal and AO RAW are its bytes.
    BakeRequest exact = fixture.Request(0.04f);
    exact.usages = {MeshMapUsage::Normal, MeshMapUsage::AO};
    const BakeResult e = Bake(baker, exact);
    CHECK(e.normal_raw == r.normal_raw && e.ao_raw == r.ao_raw && e.texel_class == r.texel_class);
    CHECK(!e.production && e.production_maps.empty());
    // `SmoothNormals` turns the rays of the hard-edged low: other hits, and the same as an exact bake's.
    exact.detail.average_normals = request.detail.average_normals = true;
    const BakeResult smooth = Bake(baker, request), smooth_exact = Bake(baker, exact);
    CHECK(smooth.texel_class != r.texel_class);
    CHECK(smooth.normal_raw == smooth_exact.normal_raw && smooth.texel_class == smooth_exact.texel_class);
    request.detail.average_normals = false;
    CHECK_EQ(r.ao.size(), texels);
    // The accounts agree with the maps: neutral values are counted, no used hit texel is changed.
    for (const MeshMapUsage usage : request.usages) {
        const UsageAccount a = AccountUsage(request, r, usage);
        CHECK_EQ(a.fallback_texels, r.fallback_texels);
        CHECK_EQ(a.used_surface.miss, r.texels.centre_miss + r.texels.back_face_hit);
        CHECK(a.fidelity_evidence == FidelityEvidence::ContainsFallback);
    }
}

void CaseProductionCasterFails() {
    // The rays go to the request's caster; when its device fails the bake starts again on the
    // processor and gives its bytes. An exact bake never asks for a caster.
    struct Broken final : RayCaster {
        std::vector<RayMeeting> Meet(std::span<const PrimaryRay> rays) override {
            CHECK(!rays.empty());
            throw CasterFailure("the device was removed");
        }
        std::vector<RaySums> Gather(std::span<const RayPoint>, const RayRules&) override { return {}; }
        std::string Device() const override { return "broken"; }
    };
    EmbreeBaker baker;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    BakeRequest request = ProductionRequest(PlaneRequest(low));
    const BakeResult expected = Bake(baker, request);
    int made = 0;
    request.rays = [&made](const std::vector<const BakeMesh*>& high, const RayFilter& filter) {
        CHECK(high.size() == 1 && filter.allowed.size() == 1);
        ++made;
        return std::make_unique<Broken>();
    };
    const BakeResult r = Bake(baker, request);
    CHECK_EQ(made, 1);
    CHECK(r.ray_device.empty() && r.ao == expected.ao && r.normal == expected.normal);
    for (const auto& [usage, map] : expected.production_maps) CHECK(r.production_maps.at(usage).map == map.map);
    BakeRequest exact = PlaneRequest(low);
    exact.rays = request.rays;
    Bake(baker, exact);
    CHECK_EQ(made, 1);
}

void CaseProductionSubsampling() {
    // 2 x 2 sub-samples of a plane average to its centre's values, Normal included; on the bevel a
    // texel is a hit when any sub-sample hits, and a mean normal has unit length.
    EmbreeBaker baker;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    BakeRequest request = ProductionRequest(PlaneRequest(low));
    request.usages = {MeshMapUsage::Normal, MeshMapUsage::Position, MeshMapUsage::WorldSpaceNormal, MeshMapUsage::Curvature};
    const BakeResult one = Bake(baker, request);
    request.detail.subsampling = 2;
    const BakeResult four = Bake(baker, request);
    CHECK(one.normal_raw == four.normal_raw);
    for (std::size_t i = 0; i < kTexels; ++i) {
        if (!UnderPlaneUv(i)) continue;
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::abs(CodeAt(one, MeshMapUsage::Position, i, c) - CodeAt(four, MeshMapUsage::Position, i, c)) <= 1);
        }
    }
    Bevel fixture;
    BakeRequest bevel = ProductionRequest(fixture.Request(0.07f));
    bevel.detail.subsampling = 2;
    const BakeResult r = Bake(baker, bevel);
    for (std::size_t i = 0; i < r.texel_class.size(); ++i) {
        if (!IsHit(r.texel_class[i])) continue;
        double length = 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            const double n = CodeAt(r, MeshMapUsage::WorldSpaceNormal, i, c) / 65535.0 * 2.0 - 1.0;
            length += n * n;
        }
        CHECK(Near(length, 1.0, 1e-3));
    }
}

/// A bake that tries further reaches (ray_reach.h): the plane over a high whose left half lies near and
/// whose right half lies deep, two regions.
struct Reaches {
    BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    BakeMesh near = fixtures::Plane("near", -2, 0, -2, 2, -0.05f);
    BakeMesh deep = fixtures::Plane("deep", 0, 2, -2, 2, -0.5f);
    BakeMesh sheets = fixtures::Merge("sheets", {fixtures::Plane("wide", -0.75f, -0.375f, -2, 2, 0.05f),
                                                 fixtures::Plane("thin", -0.25f, 0, -2, 2, 0.05f)});

    BakeRequest Request(float depth) const {
        BakeRequest request = ProductionRequest(PlaneRequest(low));
        request.detail.low_as_high = false;
        request.detail.max_height = 0.1f;
        request.detail.max_depth = depth;
        request.high = {&near, &deep};
        return request;
    }
    /// The low is of region 0; the highs are of 0, 1 and 2.
    static std::shared_ptr<RegionRules> Rules(std::size_t highs) {
        auto rules = std::make_shared<RegionRules>();
        rules->low = {{0, 0}};
        for (std::size_t h = 0; h < highs; ++h) rules->high.push_back(std::vector<std::uint16_t>(h == 2 ? 4 : 2, static_cast<std::uint16_t>(h)));
        rules->fits = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        return rules;
    }
};

void CaseProductionReaches() {
    // The texels of the right half take the longer reach, and every map is the one the longer reach
    // alone bakes; with regions they take it only where the low's region allows the deep one.
    EmbreeBaker baker;
    const Reaches scene;
    BakeRequest request = scene.Request(0.1f);
    const BakeResult before = Bake(baker, request), whole = Bake(baker, scene.Request(1.0f));
    CHECK_EQ(before.texels.centre_miss, kCovered / 2);
    CHECK(before.reach.empty() && before.texel_triangle.empty());
    request.further = {{0.1f, 1.0f}};
    request.keep_triangles = true;
    const BakeResult r = Bake(baker, request);
    CheckConservation(r);
    CHECK_EQ(r.texels.straight_hit, kCovered);
    CHECK(r.ao_raw == whole.ao_raw && r.normal_raw == whole.normal_raw);
    for (const auto& [usage, map] : whole.production_maps) CHECK(r.production_maps.at(usage).raw == map.raw);
    for (std::size_t i = 0; i < kTexels; ++i) {
        if (UnderPlaneUv(i)) CHECK_EQ(int{r.reach[i]}, i % 64 < 32 ? 0 : 1);
        CHECK(r.texel_triangle[i] < 2);
    }
    // Regions: the deep one is another; then it is one the low may show.
    const std::shared_ptr<RegionRules> rules = Reaches::Rules(2);
    request.regions = rules;
    const BakeResult apart = Bake(baker, request);
    CheckConservation(apart);
    CHECK(apart.texel_class == before.texel_class && apart.ao_raw == before.ao_raw && apart.normal_raw == before.normal_raw);
    rules->fits[0][1] = 1;
    const BakeResult kin = Bake(baker, request);
    CHECK(kin.texel_class == r.texel_class && kin.ao_raw == r.ao_raw);
    // The same bytes with other threads and by sub-samples.
    for (const std::uint32_t k : {1u, 2u}) {
        request.detail.subsampling = k;
        request.threads = 4;
        const std::string reference = SerializeResult(Bake(baker, request));
        request.threads = 1;
        CHECK(SerializeResult(Bake(baker, request)) == reference);
    }
    // What does not fit is refused before any work.
    const auto refused = [&](const std::function<void(BakeRequest&)>& change) {
        BakeRequest bad = scene.Request(0.1f);
        bad.further = {{0.1f, 1.0f}};
        change(bad);
        return ExpectThrow<ValueError>([&] { baker.bake(bad); });
    };
    CHECK(Contains(refused([](BakeRequest& bad) { bad.further = {{0.0f, 0.0f}}; }), "above 0"));
    CHECK(Contains(refused([](BakeRequest& bad) { bad.production = false; bad.usages = {MeshMapUsage::AO}; }), "production bake"));
    CHECK(Contains(refused([](BakeRequest& bad) { bad.regions = Reaches::Rules(3); }), "high meshes"));
    CHECK(Contains(refused([](BakeRequest& bad) {
        const std::shared_ptr<RegionRules> wrong = Reaches::Rules(2);
        wrong->high[1][0] = 3;
        bad.regions = wrong;
    }), "does not exist"));
}

void CaseProductionLooseSheets() {
    // Two sheets hang in front of the near half, 6 and 4 texels wide. Of the parts behind, the wide one
    // is no hit: a reach that starts under it finds the near half, and without one it stays a miss.
    EmbreeBaker baker;
    const Reaches scene;
    BakeRequest request = scene.Request(1.0f);
    request.high.push_back(&scene.sheets);
    const std::shared_ptr<RegionRules> rules = Reaches::Rules(3);
    request.regions = rules;
    const BakeResult plain = Bake(baker, request);
    CHECK(plain.reach.empty());
    rules->loose = 2;
    const BakeResult without = Bake(baker, request);
    CheckConservation(without);
    CHECK_EQ(without.loose_texels, 6u * 32u);
    CHECK_EQ(without.texels.centre_miss, 6u * 32u);
    request.further = {{0.02f, 1.0f}};
    const BakeResult r = Bake(baker, request), behind = Bake(baker, scene.Request(1.0f));
    CheckConservation(r);
    CHECK_EQ(r.texels.straight_hit, kCovered);
    for (std::size_t i = 0; i < kTexels; ++i) {
        if (!UnderPlaneUv(i)) continue;
        const std::size_t column = i % 64 - 16;
        const bool wide = column >= 4 && column < 10;
        CHECK_EQ(int{r.reach[i]}, wide ? 1 : 0);
        CHECK_EQ(int{without.reach[i]}, wide ? int{BakeResult::kNoReach} : 0);
        const int z = CodeAt(r, MeshMapUsage::Position, i, 2);
        CHECK_EQ(z, CodeAt(wide ? behind : plain, MeshMapUsage::Position, i, 2));
    }
    // A patch keeps the thin arms that touch its thick part, and a thin patch goes.
    const std::uint32_t w = 24, h = 16;
    std::vector<std::uint8_t> front(std::size_t{w} * h);
    const auto fill = [&](std::uint32_t x0, std::uint32_t x1, std::uint32_t y0, std::uint32_t y1) {
        for (std::uint32_t y = y0; y < y1; ++y) {
            for (std::uint32_t x = x0; x < x1; ++x) front[std::size_t{y} * w + x] = 1;
        }
    };
    fill(16, 20, 1, 15);
    std::vector<std::uint8_t> thick(front.size());
    std::swap(front, thick);
    fill(2, 7, 2, 7);
    fill(7, 12, 7, 8);
    std::vector<std::uint8_t> both = front;
    for (std::size_t i = 0; i < both.size(); ++i) both[i] |= thick[i];
    CHECK_EQ(KeepSheets(both, w, h), 30u);
    CHECK(both == front);
}

void CaseNearestTexels() {
    // Against every pair of texels: the distance is the least there is, and nothing beyond `within`.
    const std::uint32_t w = 53, h = 37;
    std::vector<std::uint8_t> holds(std::size_t{w} * h);
    std::uint32_t seed = 7;
    for (std::uint8_t& hold : holds) hold = (seed = seed * 1664525u + 1013904223u) >> 24 < 3;
    for (const std::uint32_t within : {0u, 5u, 100u}) {
        const std::vector<std::uint32_t> near = NearestTexels(holds, w, h, within);
        for (std::uint32_t t = 0; t < holds.size(); ++t) {
            const auto away = [&](std::uint32_t o) {
                const int dx = static_cast<int>(o % w) - static_cast<int>(t % w), dy = static_cast<int>(o / w) - static_cast<int>(t / w);
                return static_cast<std::uint32_t>(dx * dx + dy * dy);
            };
            std::uint32_t least = within * within + 1;
            for (std::uint32_t o = 0; o < holds.size(); ++o) {
                if (holds[o]) least = std::min(least, away(o));
            }
            if (least > within * within) {
                CHECK_EQ(near[t], kNoTexel);
            } else {
                CHECK(near[t] != kNoTexel && holds[near[t]] != 0);
                CHECK_EQ(away(near[t]), least);
            }
        }
    }
}

void CaseProductionThreadsInProcess() {
    EmbreeBaker baker;
    Bevel fixture;
    BakeRequest request = ProductionRequest(fixture.Request(0.04f));
    request.common.dilation_width = 5;
    request.detail.subsampling = 2;
    request.curvature.auto_min_max = true;
    request.thickness.normalization = ThicknessNormalization::RelativeToMinMax;
    std::string reference;
    for (std::uint32_t threads : {1u, 4u, std::max(1u, std::thread::hardware_concurrency())}) {
        request.threads = threads;
        const std::string bytes = SerializeResult(Bake(baker, request));
        CHECK(Contains(bytes, "PRD1"));
        if (reference.empty()) reference = bytes;
        CHECK(bytes == reference);
    }
}

void CaseProductionRefusals() {
    EmbreeBaker baker;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    const BakeRequest good = ProductionRequest(PlaneRequest(low));
    const auto refused = [&](const std::function<void(BakeRequest&)>& change) {
        BakeRequest request = good;
        change(request);
        return ExpectThrow<NotYetSupported>([&] { baker.bake(request); });
    };
    const auto wrong = [&](const std::function<void(BakeRequest&)>& change) {
        BakeRequest request = good;
        change(request);
        return ExpectThrow<ValueError>([&] { baker.bake(request); });
    };
    CHECK(Contains(refused([](BakeRequest& r) { r.position.normalization = PositionNormalization::None; }), "decision 434"));
    CHECK(Contains(refused([](BakeRequest& r) { r.thickness.normalization = ThicknessNormalization::None; }), "decision 434"));
    CHECK(Contains(refused([](BakeRequest& r) { r.curvature.lower_bound = -0.5f; }), "(-b, b)"));
    CHECK(Contains(wrong([](BakeRequest& r) { r.curvature.sampling_radius = 0.0f; }), "sampling_radius"));
    CHECK(Contains(wrong([](BakeRequest& r) { r.curvature.secondary_rays = 0; }), "secondary_rays"));
    CHECK(Contains(wrong([](BakeRequest& r) { r.thickness.spread_degrees = 200.0f; }), "Spread"));
    CHECK(Contains(wrong([](BakeRequest& r) { r.thickness.max_distance = 0.0f; }), "min_distance"));
    CHECK(Contains(wrong([](BakeRequest& r) { r.project_bounds.reset(); }), "bounds"));
    CHECK(Contains(wrong([](BakeRequest& r) { r.neutral_fallback = true; }), "neutral"));
    // The same request of an exact project: every refusal it had.
    BakeRequest exact = good;
    exact.production = false;
    exact.usages = {MeshMapUsage::Curvature};
    ExpectThrow<CapabilityError>([&] { baker.bake(exact); });
    exact.usages = {MeshMapUsage::Position};
    ExpectThrow<NotYetSupported>([&] { baker.bake(exact); });
    exact.usages = {MeshMapUsage::Thickness};
    ExpectThrow<NotYetSupported>([&] { baker.bake(exact); });
    exact.usages = {MeshMapUsage::WorldSpaceNormal};
    exact.common.dilation_width = 1;
    ExpectThrow<NotYetSupported>([&] { baker.bake(exact); });
}

void CaseProductionParameters() {
    // Centimetres through the parameter model: with the relative switch off a distance may pass
    // the reference program's range, with it on such a number is refused by name.
    BakingSession session({"creature"}, true);
    const BakingParameters creature = session.parameters("creature");
    const auto common = creature.common();
    const auto curvature = creature.baker(MeshMapUsage::Curvature);
    const auto thickness = creature.baker(MeshMapUsage::Thickness);
    BakingParameters::set({{common.at("OutputSize"), std::pair<std::int64_t, std::int64_t>{6, 6}},
                           {common.at("MaxHeight"), 0.3},
                           {common.at("MaxDepth"), 0.8},
                           {common.at("RelativeScale"), false},
                           {curvature.at("MaxDistanceRelativeScale"), false},
                           {curvature.at("SamplingRadius"), 1.5},
                           {curvature.at("NbSecondary"), std::int64_t{8}},
                           {curvature.at("AutoMinMax"), false},
                           {thickness.at("MaxDistanceRelativeScale"), false},
                           {thickness.at("MaxDistance"), 5.0},
                           {thickness.at("Spread"), 30.0},
                           {thickness.at("MaximizeRange"), EnumLabel{"Relative to ray distances"}}});
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    BakeRequest base = PlaneRequest(low);
    base.production = true;
    base.scale_to_internal = 100.0;
    base.usages = {MeshMapUsage::Curvature, MeshMapUsage::Thickness};
    const BakeRequest mapped = RequestFromParameters(creature, base).request;
    CHECK(Near(mapped.detail.max_height, 0.3, 1e-6) && Near(mapped.detail.max_depth, 0.8, 1e-6));
    CHECK(Near(mapped.curvature.sampling_radius, 1.5, 1e-6) && !mapped.curvature.relative_to_bounding_box);
    CHECK(mapped.curvature.secondary_rays == 8 && !mapped.curvature.auto_min_max);
    CHECK(mapped.curvature.lower_bound == -1.0f && mapped.curvature.upper_bound == 1.0f);
    CHECK(mapped.thickness.max_distance == 5.0f && mapped.thickness.spread_degrees == 30.0f);
    BakingParameters::set({{common.at("RelativeScale"), true}});
    const std::string message = ExpectThrow<ValueError>([&] { RequestFromParameters(creature, base); });
    CHECK(Contains(message, "MaxHeight") && Contains(message, "RelativeScale to False"));
    // An exact session keeps the reference program's range and does not store Curvature.
    BakingSession exact({"creature"});
    const BakingParameters plain = exact.parameters("creature");
    ExpectThrow<NotYetSupported>([&] { BakingParameters::set({{plain.common().at("MaxHeight"), 0.3}}); });
    ExpectThrow<NotYetSupported>([&] {
        BakingParameters::set({{plain.baker(MeshMapUsage::Curvature).at("NbSecondary"), std::int64_t{8}}});
    });
}

void CaseProductionReceipt() {
    using receipt_cases::Context;
    EmbreeBaker baker;
    Bevel fixture;
    const BakeRequest request = ProductionRequest(fixture.Request(0.04f));
    const BakeResult r = Bake(baker, request);
    ReceiptFiles files;
    const BakeReceipt receipt = BuildReceipt(request, r, baker.caps(), Context(), &files);
    CHECK(receipt.parity_status != "supported");
    CHECK(receipt.misses.has_value());
    CHECK_EQ(receipt.misses->texels, r.texels.centre_miss + r.texels.back_face_hit);
    CHECK(files.misses == EncodeMapFile(MissImage(r)));
    CHECK(receipt.misses->image_sha256 == uzp::core::Sha256Hex(files.misses));
    CHECK_EQ(files.maps.size(), request.usages.size());
    CHECK_EQ(receipt.uncertified.size(), request.usages.size());
    CHECK_EQ(receipt.high_mesh_hashes.size(), request.high.size());
    for (std::size_t u = 0; u < request.usages.size(); ++u) {
        CHECK(receipt.usages[u].map_sha256 == uzp::core::Sha256Hex(files.maps[u]));
        CHECK(files.maps[u] == EncodeMapFile(*CompatibleMap(r, request.usages[u])));
        CHECK(receipt.usages[u].raw_sha256 == uzp::core::Sha256Hex(EncodeMapFile(*RawMap(r, request.usages[u]))));
        CHECK(receipt.uncertified[u].first == request.usages[u] && !receipt.uncertified[u].second.empty());
    }
    const std::string text = ReceiptBytes(receipt);
    CHECK(Contains(text, "\"uncertified\"") && Contains(text, "\"misses\":{\"image\""));
    CHECK(Contains(text, "\"effective_radius\""));
    CHECK(SettingsJson(request).contains("production"));
    // An exact receipt has none of it: its settings hash is what it was.
    const BakeRequest exact = fixture.Request(0.04f);
    const std::string plain = ReceiptBytes(BuildReceipt(exact, Bake(baker, exact), baker.caps(), Context()));
    CHECK(!Contains(plain, "\"uncertified\"") && !SettingsJson(exact).contains("production"));
    CHECK(!Contains(plain, "\"misses\":{\"image\""));
}
