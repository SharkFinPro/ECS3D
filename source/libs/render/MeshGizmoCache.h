#ifndef MESHGIZMOCACHE_H
#define MESHGIZMOCACHE_H

#include <uuid.h>
#include <cstddef>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

class TriangleMesh;

// What draws static mesh outlines: one model per mesh, however many objects draw it, and a render object per object.
// release takes each model and render object the cache gives up.
template <typename Model, typename RenderObject>
class MeshGizmoCache {
public:
  // The owner's render object of the mesh. buildModel(mesh) runs once for a mesh and makeObject(model) once for an
  // owner's use of it; a null from either is kept, so a failure is not tried every frame.
  template <typename BuildModel, typename MakeObject, typename Release>
  std::shared_ptr<RenderObject> get(const uuids::uuid& owner, const std::shared_ptr<const TriangleMesh>& mesh,
                                    const BuildModel& buildModel, const MakeObject& makeObject, const Release& release)
  {
    if (const auto found = m_owners.find(owner); found != m_owners.end())
    {
      if (found->second.mesh == mesh.get())
      {
        return found->second.object;
      }

      forget(found, release);
    }

    auto& shared = m_models[mesh.get()];
    if (shared.owners == 0)
    {
      shared.mesh = mesh;
      shared.model = buildModel(*mesh);
    }
    ++shared.owners;

    auto object = shared.model ? makeObject(shared.model) : nullptr;
    m_owners.emplace(owner, Owned{ mesh.get(), object });

    return object;
  }

  template <typename Release>
  void drop(const uuids::uuid& owner, const Release& release)
  {
    if (const auto found = m_owners.find(owner); found != m_owners.end())
    {
      forget(found, release);
    }
  }

  template <typename Release>
  void keepOnly(const std::unordered_set<uuids::uuid>& owners, const Release& release)
  {
    for (auto it = m_owners.begin(); it != m_owners.end();)
    {
      const auto next = std::next(it);
      if (!owners.contains(it->first))
      {
        forget(it, release);
      }
      it = next;
    }
  }

  [[nodiscard]] bool holds(const uuids::uuid& owner) const { return m_owners.contains(owner); }

private:
  // The mesh is held so that its address cannot come to name another one.
  struct Shared {
    std::shared_ptr<const TriangleMesh> mesh;
    std::shared_ptr<Model> model;
    std::size_t owners = 0;
  };

  struct Owned {
    const TriangleMesh* mesh;
    std::shared_ptr<RenderObject> object;
  };

  std::unordered_map<uuids::uuid, Owned> m_owners;
  std::unordered_map<const TriangleMesh*, Shared> m_models;

  template <typename Release>
  void forget(const typename std::unordered_map<uuids::uuid, Owned>::iterator owner, const Release& release)
  {
    if (owner->second.object)
    {
      release(std::move(owner->second.object));
    }

    const auto shared = m_models.find(owner->second.mesh);
    if (--shared->second.owners == 0)
    {
      if (shared->second.model)
      {
        release(std::move(shared->second.model));
      }
      m_models.erase(shared);
    }

    m_owners.erase(owner);
  }
};

#endif //MESHGIZMOCACHE_H
