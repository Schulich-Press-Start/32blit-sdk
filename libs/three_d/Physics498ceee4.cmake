# Pip3D 498ceee4 patch: adapts upstream physics sources to the SDK build without touching the checkout.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Private Pip3D 498ceee4b8a5f0384d6d6cf3e2508d288dc47393 physics adaptation.
# Validate normalized upstream AND generated hashes; never modify dependency checkout.
# Include after ProjectionAspect498ceee4.cmake; its patched include root must be first.
function(blit3d_adapt_physics_source relative upstream_hash output_hash)
    set(source "${blit3d_pip_root}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL upstream_hash)
        message(FATAL_ERROR "Blit3D physics adaptation requires pinned ${relative}; normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Physics/World.hpp")
        string(REPLACE
            [=[static constexpr int kMaxContacts = 32;]=]
            [=[static constexpr int kMaxContacts = 48 * 47 / 2;]=]
            content "${content}")
        string(REPLACE
            [=[                void stepInternal(float deltaTime);]=]
            [=[                void (*externalForces_)(void *) = nullptr;
                void *externalForcesContext_ = nullptr;
                bool (*pairFilter_)(const void *, const RigidBody *, const RigidBody *) = nullptr;
                const void *pairFilterContext_ = nullptr;
                void stepInternal(float deltaTime);]=]
            content "${content}")
        string(REPLACE
            [=[                void updateFixed(float frameDelta);]=]
            [=[                void updateFixed(float frameDelta);
                // SDK synchronous fixed-step path: never creates or dispatches a task.
                void sdkStepExact(float dt)
                {
                        processPendingCommands();
                        applyKinematicTargets();
                        runStepJob(dt);
                        snapshotRenderTransforms();
                }
                void sdkSetExternalForces(void (*apply)(void *), void *context)
                { externalForces_ = apply; externalForcesContext_ = context; }
                // Null accepts every pair, without a call for each.
                void sdkSetPairFilter(bool (*accepts)(const void *, const RigidBody *, const RigidBody *), const void *context)
                { pairFilter_ = accepts; pairFilterContext_ = context; }
                void sdkClearContacts() { contactCount_ = 0; manifoldPool_.clear(); }
                void sdkReplaceZones(const BuoyancyZone *zones, int count)
                {
                        waterZoneCount_ = count;
                        for (int i = 0; i < count; ++i) waterZones_[i] = zones[i];
                }]=]
            content "${content}")
    elseif(relative STREQUAL "Physics/Manifold.hpp")
        string(REPLACE
            [=[static constexpr int kMaxManifolds = PhysicsConfig::MAX_MANIFOLDS;]=]
            [=[static constexpr int kMaxManifolds = 48 * 47 / 2;]=]
            content "${content}")
    elseif(relative STREQUAL "Physics/World.cpp")
        string(REPLACE
            [=[#include "Collision/Sweep.hpp"]=]
            [=[#include "Physics/Collision/Sweep.hpp"]=]
            content "${content}")
        string(REPLACE
            [=[#include "Collision/Narrowphase.hpp"]=]
            [=[#include "Physics/Collision/Narrowphase.hpp"]=]
            content "${content}")
        string(REPLACE
            [=[#include "RigidBody/Buoyancy.hpp"]=]
            [=[#include "Physics/RigidBody/Buoyancy.hpp"]=]
            content "${content}")
        string(REPLACE
            [=[#if PIP3D_TARGET_ESP32
        spawnPhysicsTask();
#endif]=]
            [=[// SDK worlds always step synchronously; no background physics task.]=]
            content "${content}")
        string(REPLACE
            [=[        if (waterZoneCount_ > 0)]=]
            [=[        if (externalForces_) externalForces_(externalForcesContext_);

        if (waterZoneCount_ > 0)]=]
            content "${content}")
        string(REPLACE
            [=[if (!aActive && !bActive)]=]
            [=[if (!aActive && !bActive && !a->isTrigger && !b->isTrigger)]=]
            content "${content}")
        string(REPLACE
            [=[if (a->isStatic && b->isStatic)]=]
            [=[if (a->isStatic && b->isStatic && !a->isTrigger && !b->isTrigger)]=]
            content "${content}")
        string(REPLACE
            [=[if (a->isKinematic && b->isKinematic)]=]
            [=[if (a->isKinematic && b->isKinematic && !a->isTrigger && !b->isTrigger)]=]
            content "${content}")
        string(REPLACE
            [=[                ContactManifold fresh = pip3D::detectCollision(a, b, deltaTime);]=]
            [=[                if (pairFilter_ && !pairFilter_(pairFilterContext_, a, b))
                    continue;

                ContactManifold fresh = pip3D::detectCollision(a, b, deltaTime);]=]
            content "${content}")
        string(REPLACE
            [=[if (maxPen > kDeepThreshold &&]=]
            [=[if (!a->isTrigger && !b->isTrigger && maxPen > kDeepThreshold &&]=]
            content "${content}")
        string(REPLACE
            [=[if (!a || !b)
            return;
        if (!a->isSleeping]=]
            [=[if (!a || !b || a->isTrigger || b->isTrigger)
            return;
        if (!a->isSleeping]=]
            content "${content}")
        string(REPLACE
            [=[if (!info || !info->hasRealContact)]=]
            [=[if (!info || !info->hasRealContact || info->bodyA->isTrigger || info->bodyB->isTrigger)]=]
            content "${content}")
        string(REPLACE
            [=[if (!other || other->isStatic || other->isKinematic)]=]
            [=[if (!other || b->isTrigger || other->isTrigger || other->isStatic || other->isKinematic)]=]
            content "${content}")
        string(REPLACE
            [=[                solver.solve(*activeContacts_[c], deltaTime, false);]=]
            [=[                // Position error uses pseudo velocities above; restitution is
                // a physical velocity target and must survive relaxation.
                solver.solve(*activeContacts_[c], deltaTime, true);]=]
            content "${content}")
    elseif(relative STREQUAL "Physics/RigidBody/Resolver.hpp")
        string(REPLACE
            [=[                    c.bias = -restF * vn;]=]
            [=[                    // solve uses vn + bias: target vn = -e * incoming vn.
                    c.bias = restF * vn;]=]
            content "${content}")
    elseif(relative STREQUAL "Physics/RigidBody/Buoyancy.hpp")
        string(REPLACE
            [=[                                          float) noexcept]=]
            [=[                                          float deltaTime) noexcept]=]
            content "${content}")
        string(REPLACE
            [=[zone.dragLinear * 0.016f]=]
            [=[zone.dragLinear * deltaTime]=]
            content "${content}")
        string(REPLACE
            [=[zone.dragAngular * 0.016f]=]
            [=[zone.dragAngular * deltaTime]=]
            content "${content}")
    elseif(relative STREQUAL "Physics/Collision/Narrowphase.hpp")
        string(REPLACE
            [=[bool bothStatic = a->isStatic && b->isStatic;]=]
            [=[bool bothStatic = a->isStatic && b->isStatic && !a->isTrigger && !b->isTrigger;]=]
            content "${content}")
    endif()
    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned physics patch failed for ${relative}; SHA256=${patched_hash}")
    endif()
    set(output "${blit3d_patched_include}/${relative}")
    get_filename_component(output_directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${output_directory}")
    if(EXISTS "${output}")
        file(SHA256 "${output}" existing_hash)
        if(existing_hash STREQUAL output_hash)
            return()
        endif()
    endif()
    file(WRITE "${output}" "${content}")
endfunction()

blit3d_adapt_physics_source("Physics/World.hpp"
    999e3e3b673866fbf68a63f63ce987179fdeeabd7d2ef82c1983325a50bf4e6a
    3ae51eee61de62f29b7e77a0be4020c692f862342c5cffe913ceac214363d22b)

blit3d_adapt_physics_source("Physics/Manifold.hpp"
    cc8ee01c434a6c67ef49eb3aa8300e8914d30307cc18550d6074cba5308604e9
    7bc1c61fefa2c7b1cad6784ff6c8a3f2e8ed0b5b18e91273305359ac84543605)

blit3d_adapt_physics_source("Physics/World.cpp"
    279d9104b10e798db11d74c4f5d50843caffe31b900be2991c2dac66a33ffb98
    8786ee6d9bb574e47380931eeb28f6a55f7392f01b1253113fb2ced7df51cf6e)

blit3d_adapt_physics_source("Physics/RigidBody/Resolver.hpp"
    9b7f58f9261a2b78812523beb691de9b9ddf7ac14f01a2ab5f986767ba5df2e5
    4ee7e25a32f9a0dff9754fe6e0ad85a8f2e72660175d59680b48916351311381)

blit3d_adapt_physics_source("Physics/RigidBody/Buoyancy.hpp"
    4213749a01bccd6b60e902282c6843c7e71b834f5e88f2671601f3115043be58
    ddad27d8b75bac8fced0ed933eb4952ccbba7139360763b8679f9255fbf1a591)

blit3d_adapt_physics_source("Physics/Collision/Narrowphase.hpp"
    5ce26a6c826bd01e31994dbe893a2b6b102442ae2a060192791d1f3608346406
    f62b0ea39eb69954401186047f590cd7bab5eade39e320cf7b15a7573633c179)

set(blit3d_physics_world_source "${blit3d_patched_include}/Physics/World.cpp")
