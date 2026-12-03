// What the land's sources share (poligon/world/land.h): game side (land.cpp) and tool side
// (world/build/land_build.cpp).
#pragma once

#include <functional>
#include <list>
#include <memory>
#include <string>

#include "poligon/core/worker.h"
#include "poligon/world/land.h"

namespace poligon {
namespace land_internal {

// The patches a land source keeps, newest or last used first; shared by the threads that ask.
struct KeptPatches {
    int capacity = 32;
    mutable Mutex mutex;
    mutable std::list<std::shared_ptr<const LandPatch>> patches;

    // The patch if it is kept (it moves to the front: patches in use stay, the oldest unused go first).
    std::shared_ptr<const LandPatch> Find(PatchCoord patch) const {
        MutexLock lock(mutex);
        for (auto it = patches.begin(); it != patches.end(); ++it) {
            if ((*it)->patch == patch) {
                patches.splice(patches.begin(), patches, it);
                return patches.front();
            }
        }
        return nullptr;
    }

    // Keeps a patch made outside the lock; if another thread kept the same patch meanwhile,
    // that one is returned (both are equal).
    std::shared_ptr<const LandPatch> Keep(std::shared_ptr<const LandPatch> made) {
        MutexLock lock(mutex);
        for (const std::shared_ptr<const LandPatch>& kept : patches) {
            if (kept->patch == made->patch) {
                return kept;
            }
        }
        patches.push_front(made);
        while (static_cast<int>(patches.size()) > capacity) {
            patches.pop_back();
        }
        return made;
    }
};


// Writes every patch (made by `cut`), then the description, into `cooked_folder`.
bool CookPatches(const LandInfo& info, const std::function<LandPatch(PatchCoord)>& cut, const std::string& name, std::uint64_t settings_hash,
                 const char* cooked_folder, std::string& error);

} // namespace land_internal
} // namespace poligon
