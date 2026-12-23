// The bake job (phase3.3_baker-evidence-publication items 2.5 and 3.3; decision 355). Included inside
// the native driver's namespace after the receipt cases: their publication fixtures
// (`receipt_cases::Published`, `PublicationProject`) are the document the job publishes into.

namespace job_cases {

/// A publisher into `p.document`: every set in one transaction (`PublishInto`), as the session's.
Publisher Into(receipt_cases::Published& p, const Capabilities& caps, std::function<void()> after = {}) {
    return [&p, caps, after](const std::vector<BakedSet>& sets, std::uint64_t job_id) {
        PublicationContext context;
        context.job_id = job_id;
        context.build_hash = "test-build";
        context.published_at = "2026-10-22T00:00:00Z";
        Publication publication;
        const std::string key = "bake-job-" + std::to_string(job_id);
        const uzp::core::RequestOutcome outcome = uzp::core::Execute(
            p.document, {"bake_start", uzp::core::json::Object{{"key", key}}, key, p.document.revision()},
            [&](uzp::core::Edit& edit) {
                for (const BakedSet& set : sets) {
                    publication.sets.push_back(
                        PublishInto(edit, p.document.revision(), *set.request, *set.result, caps, context, p.stage));
                }
            });
        if (!outcome.result || outcome.result->status != uzp::core::ResultStatus::committed) {
            throw std::runtime_error("publication failed: " + (outcome.result ? outcome.result->error : std::string("not executed")));
        }
        publication.revision = outcome.result->revision;
        if (after) after();
        return publication;
    };
}

BakeRequest JobRequest(const BakeMesh& low, const BakeMesh& high) {
    BakeRequest request = receipt_cases::OffsetPlaneRequest(low, high, {MeshMapUsage::AO, MeshMapUsage::Normal});
    request.output_size_log2[0] = request.output_size_log2[1] = 7;
    request.input_revision = "0";
    return request;
}

const BakerDetail& Detail(const BakeJobReport& report, MeshMapUsage usage) {
    for (const BakerDetail& d : report.bakers) {
        if (d.usage == usage) return d;
    }
    throw Failure(std::string("no baker detail for ") + UsageName(usage));
}

/// A project with the mesh `imported`, whose only set `fixture` bakes it as its own high mesh.
uzp::core::Project LowAsHighProject(const uzp::mesh::ImportResult& imported) {
    auto project = receipt_cases::PublicationProject(128);
    project.mesh = uzp::core::MeshReference{imported.sha256, imported.report, {}, {}};
    auto session = LoadBakingSession(project);
    const auto common = session.parameters("fixture").common();
    BakingParameters::set({{common.at("LowAsHigh"), true}, {common.at("RelativeScale"), false},
                          {common.at("OutputSize"), std::pair<std::int64_t, std::int64_t>{7, 7}},
                          {common.at("CageMode"), EnumLabel{"Distance-based"}},
                          {common.at("DilationWidth"), std::int64_t{0}},
                          {common.at("SubSampling"), EnumLabel{"None"}}});
    StoreBakingSession(session, project);
    return project;
}

/// One triangle whose data is the 96 bytes of `mesh.bin`, a file beside it.
const std::string kTriangleGltf = R"({"asset":{"version":"2.0"},"buffers":[{"uri":"mesh.bin","byteLength":96}],"bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36},{"buffer":0,"byteOffset":72,"byteLength":24}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"}],"materials":[{"name":"fixture"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"material":0}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
constexpr std::array<float, 24> kTriangle = {0,0,0, 1,0,0, 0,1,0, 0,0,1, 0,0,1, 0,0,1, 0,0, 1,0, 0,1};

/// The same triangle in one file, its corner on the x axis at `x`.
std::string TriangleAlone(float x) {
    std::array<float, 24> data = kTriangle;
    data[3] = x;
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string uri = "data:application/octet-stream;base64,";
    for (std::size_t i = 0; i < sizeof(data); i += 3) {
        const unsigned three = bytes[i] << 16 | bytes[i + 1] << 8 | bytes[i + 2];
        for (int shift = 18; shift >= 0; shift -= 6) uri += kDigits[three >> shift & 63];
    }
    std::string gltf = kTriangleGltf;
    return gltf.replace(gltf.find("mesh.bin"), 8, uri);
}

}  // namespace job_cases

void CaseBakeInputResources() {
    using namespace job_cases;
    const std::string& gltf = kTriangleGltf;
    const std::array<float, 24>& data = kTriangle;
    const std::string bytes(reinterpret_cast<const char*>(data.data()), sizeof(data));
    const auto imported = uzp::mesh::ImportMesh(gltf, "fixture.gltf", {},
        [&](const std::string&, const std::filesystem::path&) { return bytes; });
    const auto project = LowAsHighProject(imported);
    const std::string buffer_hash = uzp::core::Sha256Hex(bytes);
    std::map<std::string, std::string> resources{{imported.sha256, gltf}, {buffer_hash, bytes}};
    const auto read = [&](const std::string& hash) { return resources.at(hash); };
    const auto prepared = PrepareBakes(project, 7, read, {}, {MeshMapUsage::Normal});
    CHECK((prepared.input_resources == std::set<std::string>{imported.sha256, buffer_hash}));
    CHECK_EQ(prepared.sets.size(), 1u);
    EmbreeBaker baker;
    const auto result = Bake(baker, prepared.sets[0].request);
    auto context = receipt_cases::Context();
    context.header.resource_hashes = prepared.input_resources;
    const auto receipt = BuildReceipt(prepared.sets[0].request, result, baker.caps(), context);
    CHECK(receipt.header.resource_hashes == prepared.input_resources);
    resources[buffer_hash][0] ^= 1;
    ExpectThrow<ValueError>([&] { PrepareBakes(project, 7, read, {}, {MeshMapUsage::Normal}); });
}

/// The next bake of a project gets the meshes of the last one; another mesh, or a stored file that
/// is no longer what its name says, never does.
void CaseBakeInputsShared() {
    using namespace job_cases;
    std::map<std::string, std::string> resources;
    const auto read = [&](const std::string& hash) { return resources.at(hash); };
    const auto store = [&](float x) {
        const std::string gltf = TriangleAlone(x);
        const auto imported = uzp::mesh::ImportMesh(gltf, "fixture.gltf", uzp::mesh::ImportSettings{});
        resources[imported.sha256] = gltf;
        return LowAsHighProject(imported);
    };
    const auto one = store(1.0f);
    const auto two = store(2.0f);
    const auto width = [](const PreparedBakes& prepared) {
        float most = 0.0f;
        for (const Float3& p : prepared.sets.at(0).request.low.at(0)->positions) most = std::max(most, p.x);
        return most;
    };
    const auto first = PrepareBakes(one, 7, read, {}, {MeshMapUsage::Normal});
    const auto again = PrepareBakes(one, 8, read, {}, {MeshMapUsage::Normal});
    CHECK(again.sets.at(0).request.low.at(0) == first.sets.at(0).request.low.at(0));
    CHECK(again.input_resources == first.input_resources);
    const auto other = PrepareBakes(two, 7, read, {}, {MeshMapUsage::Normal});
    CHECK(other.sets.at(0).request.low.at(0) != first.sets.at(0).request.low.at(0));
    CHECK(width(first) == 1.0f && width(again) == 1.0f && width(other) == 2.0f);
    resources[two.mesh->resource].back() = ' ';
    ExpectThrow<ValueError>([&] { PrepareBakes(two, 7, read, {}, {MeshMapUsage::Normal}); });
}

/// A map kept for the export is the file it would be without being kept, and only for its own image.
void CaseMapFileKept() {
    MapImage image;
    image.width = 48;
    image.height = 32;
    image.channels = 1;
    for (std::uint32_t i = 0; i < 48 * 32; ++i) image.u16.push_back(static_cast<std::uint16_t>(i * i * 7));
    MapImage changed = image;
    changed.u16[700] ^= 1;
    MapImage turned = image;
    std::swap(turned.width, turned.height);
    std::vector<std::string> plain;
    for (const MapImage* m : {&image, &changed, &turned}) plain.push_back(EncodeMapFile(*m));
    CHECK(plain[0] != plain[1] && plain[0] != plain[2]);
    CHECK(EncodeMapFile(image, true) == plain[0]);
    CHECK(EncodeMapFile(image, true) == plain[0]);
    CHECK(EncodeMapFile(image) == plain[0]);
    CHECK(EncodeMapFile(changed) == plain[1]);
    CHECK(EncodeMapFile(turned) == plain[2]);
}

/// 2.5: a job bakes, reports progress, publishes at its one commit point and ends in `Success`,
/// with every baker `published`; its id is unique and a late cancel is refused.
void CaseBakeJobSuccess() {
    using namespace job_cases;
    EmbreeBaker baker;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    const BakeMesh high = NormalHigh({0, 0, 1});
    receipt_cases::Published p(receipt_cases::PublicationProject(128));
    const std::shared_ptr<BakeJob> job =
        BakeJob::Start(baker, {{JobRequest(low, high), nullptr}}, Into(p, baker.caps()));
    const std::shared_ptr<BakeJob> other =
        BakeJob::Start(baker, {{JobRequest(low, high), nullptr}}, [](const std::vector<BakedSet>&, std::uint64_t) -> Publication {
            throw std::runtime_error("unused");
        });
    CHECK(job->id() != other->id());
    double before = 0.0;
    while (!job->wait_for(std::chrono::milliseconds(1))) {
        const double now = job->progress();
        CHECK(now >= before && now <= 1.0);
        before = now;
    }
    CHECK(job->wait() == JobStatus::Success && job->progress() == 1.0);
    CHECK(!job->cancel());  // ended: a published bake stays published
    const BakeJobReport report = job->report();
    CHECK(report.stopped == StopPoint::None && !report.cancel_requested && report.error.empty());
    CHECK_EQ(report.bakers.size(), 2u);
    for (const BakerDetail& d : report.bakers) CHECK(d.outcome == BakerOutcome::Published && d.texture_set == "fixture");
    CHECK(report.publication && report.publication->revision == 1 && p.document.revision() == 1);
    CHECK_EQ(p.Set().mesh_maps.size(), 2u);
    const uzp::core::json::Object json = ReportJson(report);
    CHECK(json.at("status") == uzp::core::json::Value("Success") && json.at("stopped").IsNull());
    CHECK(json.at("committed_revision") == uzp::core::json::Value(std::int64_t{1}));
    other->wait();
}

/// 2.5, 3.3: a cancel during the cast is acknowledged at once and stops at a tile boundary:
/// `Cancel`, `before_publication`, every baker `cancelled`, nothing bound, the revision intact.
void CaseBakeJobCancelBeforePublication() {
    using namespace job_cases;
    std::atomic<BakeJob*> target{nullptr};
    std::atomic<int> acknowledged{-1};
    BakerConfig config;
    config.on_tile_done = [&](std::uint32_t) {
        BakeJob* job = target.load();
        if (job && acknowledged.load() < 0) acknowledged = job->cancel() ? 1 : 0;
    };
    EmbreeBaker baker(config);
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    const BakeMesh high = NormalHigh({0, 0, 1});
    BakeRequest request = JobRequest(low, high);
    request.output_size_log2[0] = request.output_size_log2[1] = 9;  // 1024 tiles
    request.threads = 1;
    receipt_cases::Published p(receipt_cases::PublicationProject(512));
    bool published = false;
    const std::shared_ptr<BakeJob> job = BakeJob::Start(baker, {{request, nullptr}}, [&](const std::vector<BakedSet>&, std::uint64_t) -> Publication {
        published = true;
        return {};
    });
    target = job.get();
    CHECK(job->wait() == JobStatus::Cancel);
    CHECK_EQ(acknowledged.load(), 1);
    CHECK(job->progress() < 1.0);
    const BakeJobReport report = job->report();
    CHECK(report.stopped == StopPoint::BeforePublication && report.cancel_requested && !report.publication);
    for (const BakerDetail& d : report.bakers) CHECK(d.outcome == BakerOutcome::Cancelled);
    CHECK(!published && p.document.revision() == 0 && p.Set().mesh_maps.empty());
    CHECK(!job->cancel());
    CHECK(ReportJson(report).at("stopped") == uzp::core::json::Value("before_publication"));
}

/// 2.5, 3.3: a cancel that arrives once the publication committed ends the job in `Cancel`,
/// `after_publication`, with the committed bindings intact.
void CaseBakeJobCancelAfterPublication() {
    using namespace job_cases;
    EmbreeBaker baker;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    const BakeMesh high = NormalHigh({0, 0, 1});
    receipt_cases::Published p(receipt_cases::PublicationProject(128));
    std::shared_ptr<BakeJob> job;
    std::mutex started;
    std::unique_lock<std::mutex> hold(started);  // the publisher waits until `job` is set
    bool acknowledged = false;
    job = BakeJob::Start(baker, {{JobRequest(low, high), nullptr}}, Into(p, baker.caps(), [&] {
                             const std::lock_guard<std::mutex> lock(started);
                             acknowledged = job->cancel();
                         }));
    hold.unlock();
    CHECK(job->wait() == JobStatus::Cancel && acknowledged);
    const BakeJobReport report = job->report();
    CHECK(report.stopped == StopPoint::AfterPublication && report.cancel_requested);
    CHECK(report.publication && report.publication->revision == 1);
    for (const BakerDetail& d : report.bakers) CHECK(d.outcome == BakerOutcome::Published);
    CHECK(p.document.revision() == 1 && p.Set().mesh_maps.size() == 2u);
    CHECK(ReportJson(report).at("stopped") == uzp::core::json::Value("after_publication"));
}

/// 2.5, 3.3: a baker failing on one usage fails the job with per-baker detail (that baker
/// `failed`, the other `not_published`); a cast failure fails every baker of its set; a refused
/// publication names the refused baker. Nothing is bound in any of them.
void CaseBakeJobFailures() {
    using namespace job_cases;
    const BakeMesh low = fixtures::Plane("low", -1, 1, -1, 1, 0);
    const BakeMesh high = NormalHigh({0, 0, 1});
    {
        EmbreeBaker baker;
        receipt_cases::Published p(receipt_cases::PublicationProject(128));
        BakeJobOptions options;
        options.fail_usage = {"fixture", MeshMapUsage::AO};
        const std::shared_ptr<BakeJob> job =
            BakeJob::Start(baker, {{JobRequest(low, high), nullptr}}, Into(p, baker.caps()), options);
        CHECK(job->wait() == JobStatus::Fail);
        const BakeJobReport report = job->report();
        CHECK(report.stopped == StopPoint::BeforePublication && !report.publication);
        CHECK(Detail(report, MeshMapUsage::AO).outcome == BakerOutcome::Failed);
        CHECK(Contains(Detail(report, MeshMapUsage::AO).error, "AO baker"));
        CHECK(Detail(report, MeshMapUsage::Normal).outcome == BakerOutcome::NotPublished);
        CHECK(p.document.revision() == 0 && p.Set().mesh_maps.empty());
    }
    {
        BakerConfig config;
        config.faults.embree_acquisition_failure = 0;
        EmbreeBaker baker(config);
        receipt_cases::Published p(receipt_cases::PublicationProject(128));
        const std::shared_ptr<BakeJob> job =
            BakeJob::Start(baker, {{JobRequest(low, high), nullptr}}, Into(p, baker.caps()));
        CHECK(job->wait() == JobStatus::Fail);
        const BakeJobReport report = job->report();
        CHECK(report.error_type == "CapabilityError" && Contains(report.error, "fixture"));
        for (const BakerDetail& d : report.bakers) CHECK(d.outcome == BakerOutcome::Failed && !d.error.empty());
        CHECK(p.document.revision() == 0 && p.Set().mesh_maps.empty());
    }
    {
        EmbreeBaker baker;
        const std::shared_ptr<BakeJob> job = BakeJob::Start(
            baker, {{JobRequest(low, high), nullptr}}, [](const std::vector<BakedSet>&, std::uint64_t) -> Publication {
                throw PublicationRefused("Normal refused", {{"fixture", MeshMapUsage::Normal, BakerOutcome::Refused,
                                                             "NotYetSupported", "Normal refused"}});
            });
        CHECK(job->wait() == JobStatus::Fail);
        const BakeJobReport report = job->report();
        CHECK(report.error_type == "NotYetSupported" && report.error == "Normal refused");
        CHECK(Detail(report, MeshMapUsage::Normal).outcome == BakerOutcome::Refused);
        CHECK(Detail(report, MeshMapUsage::AO).outcome == BakerOutcome::NotPublished);
    }
    // A refusal is raised by Start, before any work: no job exists.
    EmbreeBaker baker;
    BakeRequest curvature = JobRequest(low, high);
    curvature.usages = {MeshMapUsage::Curvature};
    ExpectThrow<CapabilityError>([&] {
        (void)BakeJob::Start(baker, {{JobRequest(low, high), nullptr}, {curvature, nullptr}},
                             [](const std::vector<BakedSet>&, std::uint64_t) -> Publication { return {}; });
    });
}
