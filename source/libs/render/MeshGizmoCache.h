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
// A model is kept while its mesh is alive, drawn or not, so that selecting an object again does not rebuild it.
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
      if (found->second.shared->mesh.lock() == mesh)
      {
        return found->second.object;
      }

      forget(found, release);
    }

    sweep(release);

    // Swept above, so an entry whose mesh is gone still has owners, which hold it until they are forgotten.
    auto& shared = m_models[mesh.get()];
    if (!shared || shared->mesh.lock() != mesh)
    {
      shared = std::make_shared<Shared>(Shared{ mesh, buildModel(*mesh) });
    }

    auto object = shared->model ? makeObject(shared->model) : nullptr;
    m_owners.emplace(owner, Owned{ shared, object });
    ++shared->owners;

    return object;
  }

  template <typename Release>
  void drop(const uuids::uuid& owner, const Release& release)
  {
    if (const auto found = m_owners.find(owner); found != m_owners.end())
    {
      forget(found, release);
      sweep(release);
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

    sweep(release);
  }

  [[nodiscard]] bool holds(const uuids::uuid& owner) const { return m_owners.contains(owner); }

  [[nodiscard]] bool empty() const { return m_owners.empty(); }

private:
  // Weak, so that drawing a mesh does not keep it alive.
  struct Shared {
    std::weak_ptr<const TriangleMesh> mesh;
    std::shared_ptr<Model> model;
    std::size_t owners = 0;
  };

  struct Owned {
    std::shared_ptr<Shared> shared;
    std::shared_ptr<RenderObject> object;
  };

  std::unordered_map<uuids::uuid, Owned> m_owners;
  std::unordered_map<const TriangleMesh*, std::shared_ptr<Shared>> m_models;

  template <typename Release>
  void forget(const typename std::unordered_map<uuids::uuid, Owned>::iterator owner, const Release& release)
  {
    if (owner->second.object)
    {
      release(std::move(owner->second.object));
    }

    Shared& shared = *owner->second.shared;
    if (--shared.owners == 0 && shared.mesh.expired())
    {
      releaseModel(shared, release);
    }

    m_owners.erase(owner);
  }

  template <typename Release>
  static void releaseModel(Shared& shared, const Release& release)
  {
    if (shared.model)
    {
      release(std::exchange(shared.model, nullptr));
    }
  }

  // Gives up the models of meshes that are gone and have no owner left.
  template <typename Release>
  void sweep(const Release& release)
  {
    std::erase_if(m_models, [&release](auto& entry) {
      Shared& shared = *entry.second;
      if (shared.owners != 0 || !shared.mesh.expired())
      {
        return false;
      }

      releaseModel(shared, release);
      return true;
    });
  }
};

#endif //MESHGIZMOCACHE_H
