// Native COL triangles are decoded by the game's own accessor. Only copied
// vertices are retained, so streaming a model out cannot invalidate Bullet.
void syncGroundSupport(ActivePed& target,bool force=false) {
    if(!target.physics)return;
    const auto now=*address<const std::uint32_t>(gameTime);
    if(!force && target.groundSampled && now-target.groundSampleAt<100u)return;
    target.groundSampleAt=now;target.groundSampled=true;
    btVector3 floor,normal;
    // v0.57: ask for the floor under the simulated body's weight once it has
    // one. The physics side decides from that same point whether a body has
    // gone off an edge, and two different probe points would argue at a ledge.
    const auto& fall=target.physics->fallFeedback();
    const auto drawn=bodyCentre(target.pose);
    const bool weighed=std::isfinite(fall.center.length2()) && (fall.center-drawn).length2()<1.f;
    if(sampleGround(weighed ? fall.center : drawn,floor,normal,512.f)) {
        const bool changed=target.physics->setGroundPlane(normal,floor,weighed);
        if(changed && !target.loggedGroundRefresh) {
            log("Ragdoll floor refreshed at current body position; impact-height plane replaced.\r\n");
            target.loggedGroundRefresh=true;
        }
        if(target.groundMissing)log("Ragdoll static floor reacquired.\r\n");
        target.groundMissing=false;
    } else {
        target.physics->disableGroundPlane();
        if(!target.groundMissing)log("Ragdoll floor probe missed: stale fallback plane disabled; gravity and real scenery remain active.\r\n");
        target.groundMissing=true;
    }
}

bool worldRefreshDue(const ActivePed& target,std::uint32_t now) {
    if (!target.physics) return false;
    const auto age=now-target.worldSampleAt;
    if (target.partialWorld && age>=30u) return true;
    const float moved=(bodyCentre(target.pose)-target.worldSampleCentre).length2();
    if(target.background && target.worldSampled && moved<.25f && age<950u) return false;
    return ragdoll::collisionRefreshDue(target.worldSampled,age,moved);
}
// v0.60: decoded model-space collision, kept between imports (CollisionCache.h).
ragdoll::CollisionModelCache collisionModels;

// radius: how far around the body to import. The first import of a new body
// uses a smaller one so the moment of the shot costs less; the full one
// follows a frame or two later (target.partialWorld).
void syncWorldColliders(ActivePed& target, bool force = false, float radius = 10.f) {
    if (!target.physics || !imageCode(findCollisionModels, 1) || !imageCode(getColVertex, 1)) return;
    const auto now = *address<const std::uint32_t>(gameTime);
    const auto centre = bodyCentre(target.pose);
    if ((!force && !worldRefreshDue(target,now)) || !frameWork.refreshCollision())return;
    PerformanceScope cost(PerfArea::Collision);
    target.worldSampleAt = now;
    target.worldSampled=true;
    target.worldSampleCentre = centre;
    target.partialWorld = radius < 9.99f;
    const auto find = address<void __cdecl(const Vec3&, float, bool, short*, short, Ped**,
                                            bool, bool, bool, bool, bool)>(findCollisionModels);
    const auto vertex = address<void __thiscall(const void*, Vec3&, int)>(getColVertex);
    std::array<Ped*, 128> entities{};
    short count = 0;
    // Off the map there is no scenery, and the game's search must not be asked.
    if (onMap(centre, radius)) find(toRwVector(centre), radius, true, &count, static_cast<short>(entities.size()), entities.data(),
         true, false, false, true, false);
    const void* const* models = nullptr;
    std::memcpy(&models, address<const void>(modelInfoTableOperand), sizeof(models));
    // Reuse bounded CPU scratch, never native pointers. Shared face vertices
    // are validated/decoded once per model rather than once per face corner.
    static ragdoll::CollisionVertices decodedVertices;
    static std::vector<ragdoll::WorldTriangle> triangles;
    triangles.clear();
    triangles.reserve(2048);
    for (int i = 0; i < std::clamp<int>(count, 0, entities.size()) &&
                        triangles.size() < ragdoll::maxWorldTriangles; ++i) {
        auto* entity = entities[i];
        if (!accessible(entity, 0x60)) continue;
        const unsigned type = field<unsigned char>(entity, 0x50) & 7u;
        const unsigned flags = field<unsigned char>(entity, 0x51);
        if (!(flags & 1u) || (type != 1u && !(type == 4u && (flags & 4u)))) continue;
        const int model = field<short>(entity, 0x5C);
        if (!models || model < 0 || model > 16383 || !accessible(models + model, sizeof(void*))) continue;
        const auto* info = static_cast<const std::byte*>(models[model]);
        if (!accessible(info, 0x20)) continue;
        const std::byte* collision = nullptr;
        std::memcpy(&collision, info + 0x1C, sizeof(collision));
        if (!accessible(collision, colTriangles + sizeof(void*))) continue;
        btTransform placement;
        if (!readTransform(field<RwMatrix>(entity, 0x04), placement)) continue;
        const auto number = [&](std::size_t offset) {
            std::uint16_t value; std::memcpy(&value, collision + offset, sizeof(value)); return value;
        };
        const auto pointer = [&](std::size_t offset) {
            const std::byte* value; std::memcpy(&value, collision + offset, sizeof(value)); return value;
        };
        const auto boxCount = number(colBoxesCount), sphereCount = number(colSpheresCount);
        const auto triangleCount = number(colTrianglesCount);
        const auto* boxes = pointer(colBoxes);
        const auto* spheres = pointer(colSpheres);
        const auto* indices = pointer(colTriangles);
        const auto* vertices = pointer(colVertices);
        const bool facesReadable = triangleCount <= 32768 && accessible(indices, static_cast<std::size_t>(triangleCount) * 8u);
        const bool boxesReadable = boxCount <= 1024 && accessible(boxes, static_cast<std::size_t>(boxCount) * 28u);
        const bool spheresReadable = sphereCount <= 1024 && accessible(spheres, static_cast<std::size_t>(sphereCount) * 20u);
        ragdoll::CollisionModelKey key;
        key.collision = reinterpret_cast<std::uintptr_t>(collision);
        key.faces = reinterpret_cast<std::uintptr_t>(indices);
        key.vertices = reinterpret_cast<std::uintptr_t>(vertices);
        key.boxes = reinterpret_cast<std::uintptr_t>(boxes);
        key.spheres = reinterpret_cast<std::uintptr_t>(spheres);
        key.faceCount = facesReadable ? triangleCount : 0;
        key.boxCount = boxesReadable ? boxCount : 0;
        key.sphereCount = spheresReadable ? sphereCount : 0;
        if (facesReadable && triangleCount) key.sample = ragdoll::sampleBytes(key.sample, indices, std::min<std::size_t>(triangleCount * 8u, 24u));
        if (facesReadable && triangleCount && accessible(vertices, 12)) key.sample = ragdoll::sampleBytes(key.sample, vertices, 12);
        if (boxesReadable && boxCount) key.sample = ragdoll::sampleBytes(key.sample, boxes, 28);
        if (spheresReadable && sphereCount) key.sample = ragdoll::sampleBytes(key.sample, spheres, 20);
        const auto* cached = collisionModels.find(key, now);
        if (!cached) {
            // Decode once, in model space. Same validation as before v0.60.
            static std::vector<ragdoll::WorldTriangle> local;
            local.clear();
            const auto keep = [&](const btVector3& a, const btVector3& b, const btVector3& c) {
                if ((b - a).cross(c - a).length2() > .000001f) local.push_back({a, b, c});
            };
            const auto sane = [](const btVector3& v) {
                return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z()) &&
                       v.length2() < 4000000.f;
            };
            if (facesReadable) {
                const auto span=ragdoll::collisionVertexSpan(indices,triangleCount);
                const bool readableSpan=accessible(vertices,span*sizeof(Vec3));
                decodedVertices.reset(span);
                const auto decode=[&](std::size_t index)->std::optional<btVector3> {
                    if(!vertices || (!readableSpan && !accessible(vertices+index*sizeof(Vec3),sizeof(Vec3))))return {};
                    Vec3 point{};vertex(collision,point,static_cast<int>(index));
                    if(!sane(toVector(point)))return {};
                    return toVector(point);
                };
                for (unsigned t = 0; t < triangleCount; ++t) {
                    std::uint16_t index[3];
                    std::memcpy(index, indices + t * 8u, sizeof(index));
                    std::array<btVector3, 3> points;
                    bool valid = true;
                    for (unsigned n = 0; n < 3; ++n) {
                        const auto* point=decodedVertices.get(index[n],decode);
                        if(!point){valid=false;break;}
                        points[n]=*point;
                    }
                    if (valid) keep(points[0], points[1], points[2]);
                }
            }
            if (boxesReadable) {
                constexpr unsigned faces[12][3]{{0,2,3},{0,3,1},{4,5,7},{4,7,6},{0,1,5},{0,5,4},
                                                {2,6,7},{2,7,3},{0,4,6},{0,6,2},{1,3,7},{1,7,5}};
                for (unsigned box = 0; box < boxCount; ++box) {
                    Vec3 minimum, maximum;
                    std::memcpy(&minimum, boxes + box * 28u, sizeof(minimum));
                    std::memcpy(&maximum, boxes + box * 28u + 12u, sizeof(maximum));
                    const auto lo = toVector(minimum), hi = toVector(maximum);
                    if (!sane(lo) || !sane(hi) || hi.x() <= lo.x() || hi.y() <= lo.y() || hi.z() <= lo.z()) continue;
                    std::array<btVector3, 8> corners;
                    for (unsigned c = 0; c < 8; ++c)
                        corners[c] = btVector3(c & 1u ? hi.x() : lo.x(), c & 2u ? hi.y() : lo.y(), c & 4u ? hi.z() : lo.z());
                    for (const auto& face : faces) keep(corners[face[0]], corners[face[1]], corners[face[2]]);
                }
            }
            if (spheresReadable) {
                for (unsigned sphere = 0; sphere < sphereCount; ++sphere) {
                    Vec3 origin; float sphereRadius;
                    std::memcpy(&origin, spheres + sphere * 20u, sizeof(origin));
                    std::memcpy(&sphereRadius, spheres + sphere * 20u + 12u, sizeof(sphereRadius));
                    if (!sane(toVector(origin)) || !(sphereRadius > .02f && sphereRadius < 30.f)) continue;
                    const auto point = [&](unsigned ring, unsigned side) {
                        const float latitude = -SIMD_HALF_PI + SIMD_PI * ring / 6.f;
                        const float longitude = SIMD_2_PI * side / 12.f;
                        return toVector(origin) + btVector3(btCos(latitude) * btCos(longitude),
                            btCos(latitude) * btSin(longitude), btSin(latitude)) * sphereRadius;
                    };
                    for (unsigned ring = 0; ring < 6; ++ring) for (unsigned side = 0; side < 12; ++side) {
                        const auto a = point(ring, side), b = point(ring, side + 1);
                        const auto c = point(ring + 1, side), d = point(ring + 1, side + 1);
                        keep(a, b, c); keep(b, d, c);
                    }
                }
            }
            cached = &collisionModels.store(key, local, now);
        }
        ragdoll::appendNearbyTriangles(*cached, placement, centre, radius, triangles, ragdoll::maxWorldTriangles);
    }
    target.physics->setWorldGeometry(triangles);
    if (!target.loggedWorldMesh && !triangles.empty()) {
        char message[96];
        std::snprintf(message, sizeof(message), "World collision imported: %u triangles.\r\n", static_cast<unsigned>(triangles.size()));
        log(message);
        target.loggedWorldMesh = true;
    }
}
