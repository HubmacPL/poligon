// What entities need of each other: references to other entities (EntityRef) as text and as values, and
// components that need others beside them.
#include <algorithm>
#include <cstdio>

#include "scene_internal.h"

namespace poligon {

namespace {

// An EntityRef whose entity is not there: a hash of its text, which the scene keeps. No flecs entity has
// this bit.
const std::uint64_t kLostBit = std::uint64_t{1} << 63;

flecs::entity GetSceneParent(flecs::entity entity) {
    const flecs::entity parent = entity.parent();
    return parent && parent.has<SceneEntity>() ? parent : flecs::entity();
}

// From the top down to the entity.
std::vector<flecs::entity> GetChain(flecs::entity entity) {
    std::vector<flecs::entity> chain;
    for (flecs::entity up = entity; up; up = GetSceneParent(up)) {
        chain.push_back(up);
    }
    std::reverse(chain.begin(), chain.end());
    return chain;
}

flecs::entity FindChild(const Scene& scene, flecs::entity parent, const std::string& part) {
    int unnamed = 0;
    for (const flecs::entity child : scene.GetChildren(parent, true)) {
        const std::string name = child.name().c_str();
        if (name.empty() ? part == "#" + std::to_string(unnamed++) : part == name) {
            return child;
        }
    }
    return flecs::entity();
}

} // namespace

flecs::entity EntityRef::Get(const flecs::world& world) const {
    if (id == 0 || (id & kLostBit) != 0 || !world.is_alive(id)) {
        return flecs::entity();
    }
    return flecs::entity(world.c_ptr(), id);
}

std::string Scene::GetEntityRefText(flecs::entity holder, EntityRef ref) const {
    if ((ref.id & kLostBit) != 0) {
        const auto found = impl_->lost_refs.find(ref.id);
        return found != impl_->lost_refs.end() ? found->second : "-";
    }
    const flecs::entity target = ref.Get(world_);
    if (!target || !target.has<SceneEntity>()) {
        return "-";
    }
    const std::vector<flecs::entity> to = GetChain(target);
    if (impl_->refs_within && std::find(to.begin(), to.end(), impl_->refs_within) == to.end()) {
        return "-";
    }
    const std::vector<flecs::entity> from = holder && holder.is_alive() ? GetChain(holder) : std::vector<flecs::entity>();
    size_t common = 0;
    while (common < from.size() && common < to.size() && from[common] == to[common]) {
        ++common;
    }
    if (common == 0) {
        return GetEntityPath(target);
    }
    // Under the same entity at the top: from the holder on, so that a copy and a prefab point at their own.
    std::string text;
    for (size_t i = common; i < from.size(); ++i) {
        text += text.empty() ? ".." : "/..";
    }
    if (text.empty()) {
        text = ".";
    }
    for (size_t i = common; i < to.size(); ++i) {
        const std::string path = GetEntityPath(to[i]);
        text += "/" + path.substr(path.find_last_of('/') + 1);
    }
    return text;
}

flecs::entity Scene::FindEntityByRefText(flecs::entity holder, const std::string& text) const {
    if (text.empty() || text == "-") {
        return flecs::entity();
    }
    flecs::entity found;
    size_t start = 0;
    if (text[0] == '.') {
        found = holder;
    } else {
        // The usual one, an entity with a name at the top, is found without going through all of them.
        const size_t slash = std::min(text.find('/'), text.size());
        const std::string name = text.substr(0, slash);
        const ecs_entity_t id = name[0] == '#' ? 0 : ecs_lookup_child(world_.c_ptr(), 0, name.c_str());
        found = id != 0 ? flecs::entity(world_.c_ptr(), id) : flecs::entity();
        if (!found || !found.has<SceneEntity>()) {
            return FindEntityByPath(text);
        }
        start = slash + 1;
    }
    while (found && start <= text.size()) {
        const size_t slash = std::min(text.find('/', start), text.size());
        const std::string part = text.substr(start, slash - start);
        if (part == "..") {
            found = GetSceneParent(found);
        } else if (part != ".") {
            found = FindChild(*this, found, part);
        }
        start = slash + 1;
    }
    return found;
}

bool Scene::ReadEntityRef(flecs::entity holder, const std::string& text, EntityRef& ref, std::string& error) {
    ref = EntityRef{};
    if (text == "-") {
        return true;
    }
    const flecs::entity target = FindEntityByRefText(holder, text);
    if (target) {
        ref.id = target.id();
        return true;
    }
    if (!impl_->keeps_lost_refs) {
        error = "there is no entity \"" + text + "\"";
        return false;
    }
    ref = impl_->MakeLostRef(text);
    return true;
}

EntityRef Scene::Impl::MakeLostRef(const std::string& text) {
    const EntityRef ref{HashName(text) | kLostBit};
    lost_refs[ref.id] = text;
    return ref;
}

bool Scene::Impl::HoldsRefs(flecs::entity_t type) const {
    if (type == world.component<EntityRef>().id()) {
        return true;
    }
    const EcsStruct* structure = ecs_get(world.c_ptr(), type, EcsStruct);
    if (structure == nullptr) {
        return false;
    }
    const int count = ecs_vec_count(&structure->members);
    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
    for (int i = 0; i < count; ++i) {
        if (HoldsRefs(members[i].type)) {
            return true;
        }
    }
    return false;
}

namespace {

void VisitRefs(const Scene::Impl& impl, flecs::entity_t type, char* data, const std::string& path, const std::function<void(const std::string&, EntityRef&)>& visit) {
    const ecs_world_t* world = impl.world.c_ptr();
    if (type == impl.world.component<EntityRef>().id()) {
        visit(path, *reinterpret_cast<EntityRef*>(data));
        return;
    }
    const EcsStruct* structure = ecs_get(world, type, EcsStruct);
    if (structure == nullptr) {
        return;
    }
    const int count = ecs_vec_count(&structure->members);
    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
    for (int i = 0; i < count; ++i) {
        if (!impl.HoldsRefs(members[i].type)) {
            continue;
        }
        const ecs_type_info_t* info = ecs_get_type_info(world, members[i].type);
        for (int element = 0; element < std::max(1, members[i].count); ++element) {
            VisitRefs(impl, members[i].type, data + members[i].offset + element * info->size, path + "." + members[i].name, visit);
        }
    }
}

} // namespace

void Scene::Impl::ForEachRef(const std::function<void(flecs::entity, const std::string&, EntityRef&)>& visit) const {
    for (const flecs::entity_t component : components) {
        if (!HoldsRefs(component)) {
            continue;
        }
        const std::string name = ecs_get_name(world.c_ptr(), component);
        scene_entities.each([&](flecs::entity entity, const SceneEntity&) {
            if (entity.has(component)) {
                VisitRefs(*this, component, static_cast<char*>(ecs_get_mut_id(world.c_ptr(), entity.id(), component)), name,
                          [&](const std::string& path, EntityRef& ref) { visit(entity, path, ref); });
            }
        });
    }
}

void Scene::ResolveEntityRefs() {
    impl_->ForEachRef([this](flecs::entity holder, const std::string&, EntityRef& ref) {
        const auto lost = impl_->lost_refs.find(ref.id);
        if ((ref.id & kLostBit) != 0 && lost != impl_->lost_refs.end()) {
            const flecs::entity target = FindEntityByRefText(holder, lost->second);
            if (target) {
                ref.id = target.id();
            }
        }
    });
}

void Scene::Impl::LoseRefsInto(const Scene& scene, flecs::entity top) {
    ForEachRef([&](flecs::entity holder, const std::string&, EntityRef& ref) {
        const flecs::entity target = ref.Get(world);
        const auto is_under = [top](flecs::entity entity) {
            while (entity && entity != top) {
                entity = entity.parent();
            }
            return static_cast<bool>(entity);
        };
        if (target && target != top && is_under(target)) {
            ref = MakeLostRef(scene.GetEntityRefText(holder, ref));
        }
    });
}

std::vector<LostEntityRef> Scene::FindLostEntityRefs() const {
    std::vector<LostEntityRef> lost;
    impl_->ForEachRef([&](flecs::entity holder, const std::string& path, EntityRef& ref) {
        if (ref.id != 0 && !ref.Get(world_)) {
            const std::string text = GetEntityRefText(holder, ref);
            lost.push_back({holder, path, text == "-" ? std::string() : text});
        }
    });
    return lost;
}

// --- Components that need others ---

void Scene::RequireComponent(const std::string& component, const std::string& required) {
    std::vector<std::string>& all = impl_->required[component];
    if (std::find(all.begin(), all.end(), required) == all.end()) {
        all.push_back(required);
    }
}

std::vector<std::string> Scene::GetRequiredComponents(const std::string& component) const {
    const auto found = impl_->required.find(component);
    return found != impl_->required.end() ? found->second : std::vector<std::string>();
}

flecs::entity_t Scene::FindComponentByName(const std::string& name) const {
    for (const flecs::entity_t component : impl_->components) {
        const char* own = ecs_get_name(world_.c_ptr(), component);
        if (own != nullptr && name == own) {
            return component;
        }
    }
    return 0;
}

std::vector<MissingComponent> Scene::FindMissingComponents(flecs::entity entity) const {
    std::vector<MissingComponent> missing;
    for (const auto& [component, needed] : impl_->required) {
        const flecs::entity_t id = FindComponentByName(component);
        if (id == 0 || !entity.has(id)) {
            continue;
        }
        for (const std::string& one : needed) {
            const flecs::entity_t needed_id = FindComponentByName(one);
            if (needed_id == 0 || !entity.has(needed_id)) {
                missing.push_back({component, one});
            }
        }
    }
    return missing;
}

std::vector<std::string> Scene::FindComponentsNeeding(flecs::entity entity, const std::string& component) const {
    std::vector<std::string> needing;
    for (const auto& [name, needed] : impl_->required) {
        const flecs::entity_t id = FindComponentByName(name);
        if (id != 0 && entity.has(id) && std::find(needed.begin(), needed.end(), component) != needed.end()) {
            needing.push_back(name);
        }
    }
    return needing;
}

void Scene::PrintProblems() const {
    for (const LostEntityRef& lost : FindLostEntityRefs()) {
        std::fprintf(stderr, "scene: %s: %s: there is no entity \"%s\"\n", GetEntityPath(lost.holder).c_str(), lost.member.c_str(), lost.text.c_str());
    }
    if (!impl_->required.empty()) {
        impl_->scene_entities.each([this](flecs::entity entity, const SceneEntity&) {
            for (const MissingComponent& missing : FindMissingComponents(entity)) {
                std::fprintf(stderr, "scene: %s: %s needs a %s\n", GetEntityPath(entity).c_str(), missing.component.c_str(), missing.needed.c_str());
            }
        });
    }
}

} // namespace poligon
