// The rays of a production bake (src/bake/gpu_rays.h, ray_caster.h): `MeetMain` casts one primary
// ray per sub-sample, `GatherMain` the AO, Curvature and Thickness rays of a point and sums them. The
// rules are those of the processor's way (src/bake/embree_baker.cpp, production_maps.cpp and
// sampling.cpp), in single precision. A mesh is one instance, its id the mesh's index; a triangle's front is
// the side its normal (p1 - p0) x (p2 - p0) points to, which is DirectX's own rule.

struct Ray {
    float3 origin;
    uint part;
    float3 direction;
    float tMax;
};

struct Meeting {
    uint mesh;  // 0xFFFFFFFF: nothing
    uint prim;
    float u;
    float v;
    float t;
};

struct Origin {
    float3 position;
    uint turn1;
    float3 normal;
    uint turn2;
    uint mesh;
    uint prim;
    uint sub;
    float size;
};

struct Sums {
    uint escaped;
    uint back;
    uint self;
    uint probes;
    float heights;
    float distances;
};

// DX12 reads every resource from `ResourceDescriptorHeap` at the indices in the root constants. Vulkan
// (`__spirv__`) has the vendored fixed bindings: storage buffers from 64, the TLAS at 80 (UZP-MOD-007).
#if defined(__spirv__)
[[vk::binding(64, 0)]] StructuredBuffer<Ray> v_rays;
[[vk::binding(65, 0)]] RWStructuredBuffer<Meeting> v_meetings;
[[vk::binding(66, 0)]] StructuredBuffer<uint> v_table;
[[vk::binding(67, 0)]] StructuredBuffer<Origin> v_origins;
[[vk::binding(68, 0)]] RWStructuredBuffer<Sums> v_sums;
[[vk::binding(80, 0)]] RaytracingAccelerationStructure v_tlas;
#define RAYS v_rays
#define MEETINGS v_meetings
#define TABLE v_table
#define ORIGINS v_origins
#define SUMS v_sums
#define TLAS v_tlas
#else
#define RAYS rays
#define MEETINGS meetings
#define TABLE table
#define ORIGINS origins
#define SUMS sums
#define TLAS tlas
#endif

cbuffer Params : register(b0) {
    uint g_count;
    uint g_input;
    uint g_output;
    uint g_tlas;
    uint4 g_a;
    uint4 g_b;
    uint4 g_c;
};

static const float kTwoPi = 6.28318530717958648;
static const float kTurn = 2.3283064365386963e-10;  // 2^-32
// The least distance of an AO hit, as a share of the origin's largest coordinate: nearer than this, single
// precision cannot tell the facet a ray leaves from one it meets.
static const float kNearest = 9.5367431640625e-7;  // 2^-20
// The same on Vulkan as a share of the size of the triangle the ray leaves: a card of AMD places the hits of a
// flat ray in a large triangle that far off.
static const float kNearestOfTriangle = 3.0517578125e-5;  // 2^-15

RayDesc MakeRay(float3 origin, float3 direction, float tMin, float tMax) {
    RayDesc ray;
    ray.Origin = origin;
    ray.TMin = tMin;
    ray.Direction = direction;
    ray.TMax = tMax;
    return ray;
}

// g_a: x the filter (0: every hit counts, 1: front faces only, 2: by the table), y the table (per part and
// mesh: bit 0 the ray may meet it, bit 1 it passes its back faces), z the meshes.
[numthreads(64, 1, 1)]
void MeetMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= g_count) return;
#if !defined(__spirv__)
    StructuredBuffer<Ray> rays = ResourceDescriptorHeap[g_input];
    RWStructuredBuffer<Meeting> meetings = ResourceDescriptorHeap[g_output];
    RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_tlas];
#endif
    const Ray ray = RAYS[id.x];
    const uint flags = g_a.x == 0 ? RAY_FLAG_FORCE_OPAQUE
                     : g_a.x == 1 ? (RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_CULL_BACK_FACING_TRIANGLES)
                                  : RAY_FLAG_FORCE_NON_OPAQUE;
    RayQuery<RAY_FLAG_NONE> query;
    query.TraceRayInline(TLAS, flags, 0xFF, MakeRay(ray.origin, ray.direction, 0.0, ray.tMax));
    while (query.Proceed()) {
        if (query.CandidateType() != CANDIDATE_NON_OPAQUE_TRIANGLE) continue;
#if !defined(__spirv__)
        StructuredBuffer<uint> table = ResourceDescriptorHeap[g_a.y];
#endif
        const uint rule = TABLE[ray.part * g_a.z + query.CandidateInstanceID()];
        if ((rule & 1u) != 0u && ((rule & 2u) == 0u || query.CandidateTriangleFrontFace())) {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    Meeting meeting = (Meeting)0;
    meeting.mesh = 0xFFFFFFFFu;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
        const float2 weights = query.CommittedTriangleBarycentrics();
        meeting.mesh = query.CommittedInstanceID();
        meeting.prim = query.CommittedPrimitiveIndex();
        meeting.u = weights.x;
        meeting.v = weights.y;
        meeting.t = query.CommittedRayT();
    }
    MEETINGS[id.x] = meeting;
}

// sampling.cpp `TexelSample`: the Hammersley point `index` of `count`, turned by the texel's offsets.
float2 TexelSample(Origin at, uint index, uint count) {
    float u1 = float(index) / float(count) + float(at.turn1) * kTurn;
    if (u1 >= 1.0) u1 -= 1.0;
    return float2(u1, float(reversebits(index) + at.turn2) * kTurn);
}

// sampling.cpp `AroundNormal` (Duff et al. 2017, listing 3).
float3 AroundNormal(float x, float y, float up, float3 n) {
    const float s = n.z >= 0.0 ? 1.0 : -1.0;
    const float a = -1.0 / (s + n.z);
    const float b = n.x * n.y * a;
    const float3 t = float3(1.0 + s * n.x * n.x * a, s * b, -s * n.x);
    const float3 bt = float3(b, s + n.y * n.y * a, -n.y);
    return x * t + y * bt + up * n;
}

// sampling.cpp `ConeDirection`; with `cone` 0 it is `HemisphereDirection`.
float3 ConeDirection(bool cosine, float2 at, float cone, float3 n) {
    const float up = cosine ? sqrt(saturate(1.0 - at.x * (1.0 - cone * cone))) : 1.0 - at.x * (1.0 - cone);
    const float radius = sqrt(saturate(1.0 - up * up));
    return AroundNormal(radius * cos(kTwoPi * at.y), radius * sin(kTwoPi * at.y), up, n);
}

// `HemisphereDirection` takes the uniform height from the sample itself, not from one minus it.
float3 HemisphereDirection(bool cosine, float2 at, float3 n) {
    if (cosine) return ConeDirection(true, at, 0.0, n);
    const float radius = sqrt(saturate(1.0 - at.x * at.x));
    return AroundNormal(radius * cos(kTwoPi * at.y), radius * sin(kTwoPi * at.y), at.x, n);
}

// g_a: x the sub-samples of a texel, y the AO rays, z and w their near and far ends. g_b: x the Curvature
// probes, y their radius, z the Thickness rays, w the cosine of their cone's half angle. g_c: x and y
// their near and far ends, z bit 0 the AO rays and bit 1 the Thickness rays lie by the cosine.
[numthreads(64, 1, 1)]
void GatherMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= g_count) return;
#if !defined(__spirv__)
    StructuredBuffer<Origin> origins = ResourceDescriptorHeap[g_input];
    RWStructuredBuffer<Sums> sums = ResourceDescriptorHeap[g_output];
    RaytracingAccelerationStructure tlas = ResourceDescriptorHeap[g_tlas];
#endif
    const Origin at = ORIGINS[id.x];
    const float3 n = at.normal;
    Sums sum = (Sums)0;

    const uint aoRays = g_a.y;
    const float3 reach = abs(at.position);
    float nearest = max(asfloat(g_a.z), kNearest * max(reach.x, max(reach.y, reach.z)));
#if defined(__spirv__)
    nearest = min(max(nearest, kNearestOfTriangle * at.size), asfloat(g_a.w));  // Vulkan: never past the far end
#endif
    for (uint i = 0; i < aoRays; ++i) {
        const float3 direction =
            HemisphereDirection((g_c.z & 1u) != 0u, TexelSample(at, at.sub * aoRays + i, aoRays * g_a.x), n);
        RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
        query.TraceRayInline(TLAS, RAY_FLAG_NONE, 0xFF, MakeRay(at.position, direction, nearest, asfloat(g_a.w)));
        query.Proceed();
        if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT) {
            ++sum.escaped;
        } else if (query.CommittedInstanceID() == at.mesh && query.CommittedPrimitiveIndex() == at.prim) {
            ++sum.self;
        } else if (!query.CommittedTriangleFrontFace()) {
            ++sum.back;
        }
    }

    const float radius = asfloat(g_b.y);
    for (uint k = 0; k < g_b.x; ++k) {
        const float angle = kTwoPi * float(k) / float(g_b.x);
        const float3 side = AroundNormal(cos(angle), sin(angle), 0.0, n);
        RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_CULL_BACK_FACING_TRIANGLES> query;
        query.TraceRayInline(TLAS, RAY_FLAG_NONE, 0xFF,
                             MakeRay(at.position + (n * (2.0 * radius) + side * radius), -n, 0.0, 4.0 * radius));
        query.Proceed();
        if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
            sum.heights += 2.0 * radius - query.CommittedRayT();
            ++sum.probes;
        }
    }

    const uint walls = g_b.z;
    const float most = asfloat(g_c.y);
    for (uint w = 0; w < walls; ++w) {
        const float3 direction = ConeDirection((g_c.z & 2u) != 0u, TexelSample(at, at.sub * walls + w, walls * g_a.x),
                                               asfloat(g_b.w), -n);
        RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> query;
        query.TraceRayInline(TLAS, RAY_FLAG_NONE, 0xFF, MakeRay(at.position, direction, asfloat(g_c.x), most));
        while (query.Proceed()) {  // both sides, but not the triangle the point lies on
            if (query.CandidateInstanceID() != at.mesh || query.CandidatePrimitiveIndex() != at.prim) {
                query.CommitNonOpaqueTriangleHit();
            }
        }
        sum.distances += query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? min(query.CommittedRayT(), most) : most;
    }
    SUMS[id.x] = sum;
}
