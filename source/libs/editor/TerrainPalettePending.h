#ifndef TERRAINPALETTEPENDING_H
#define TERRAINPALETTEPENDING_H

#include <terrain/TerrainPalette.h>
#include <terrain/TerrainStore.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>
#include <uuid.h>

// The palette edits this editor has sent and the server has not yet confirmed, per terrain. The editor applies a palette
// edit locally before sending it, so a snapshot that was already in flight can bring back the palette from before the
// edit. Applying that one would make the next edit start from a palette the server no longer holds, and the server would
// refuse it. A snapshot is judged by the hash of the palette it carries (terrain::paletteHash), with no ImGui.
class TerrainPalettePending {
public:
  enum class Verdict {
    adopt,     // nothing is pending for the terrain: the snapshot's palette stands
    keepLocal, // the snapshot predates a pending edit: the local palette stays
    confirmed, // the snapshot holds the newest local palette: nothing is pending any more
    replaced   // the snapshot differs from every palette this editor made: the server's palette stands
  };

  struct Held {
    uuids::uuid terrain;
    std::vector<terrain::TerrainMaterial> palette;
  };

  // An edit made from the palette hashed fromHash that leaves the palette hashed toHash, applied locally and sent.
  void record(const uuids::uuid& terrain, const uint64_t fromHash, const uint64_t toHash)
  {
    if (fromHash == toHash)
    {
      return;
    }

    Chain& chain = m_chains[terrain];
    chain.steps.push_back({ fromHash, toHash });
    chain.staleSeen = 0;
  }

  [[nodiscard]] bool pending(const uuids::uuid& terrain) const
  {
    return m_chains.contains(terrain);
  }

  void clear()
  {
    m_chains.clear();
  }

  // The local palettes of the terrains with pending edits, taken before a snapshot is applied.
  [[nodiscard]] std::vector<Held> hold(const terrain::TerrainStore& store) const
  {
    std::vector<Held> held;

    for (const auto& [terrain, chain] : m_chains)
    {
      if (const auto* description = store.description(terrain))
      {
        held.push_back({ terrain, description->palette });
      }
    }

    return held;
  }

  // Judges the snapshot already applied to the store against the held palettes, puts back each local palette the
  // snapshot predates, and returns the terrains whose local palette the server's replaced. A snapshot of another
  // project load forgets everything.
  std::vector<uuids::uuid> reconcile(terrain::TerrainStore& store, const std::vector<Held>& held,
                                     const bool sameProject)
  {
    std::vector<uuids::uuid> replaced;

    if (!sameProject)
    {
      clear();
      return replaced;
    }

    std::erase_if(m_chains, [&held](const auto& entry) {
      return std::ranges::none_of(held, [&entry](const Held& item) { return item.terrain == entry.first; });
    });

    for (const Held& item : held)
    {
      const auto* now = store.description(item.terrain);
      if (!now)
      {
        m_chains.erase(item.terrain);
        continue;
      }

      const Verdict verdict = observe(item.terrain, terrain::paletteHash(now->palette));

      if (verdict == Verdict::keepLocal)
      {
        auto kept = *now;
        kept.palette = item.palette;
        store.applyDescription(kept);
      }
      else if (verdict == Verdict::replaced)
      {
        replaced.push_back(item.terrain);
      }
    }

    return replaced;
  }

  // Judges a snapshot's palette hash and updates the chain. A snapshot holding the result of an edit
  // confirms that edit and every one before it; a palette an edit was made from predates that edit. The server answers each edit with
  // a snapshot, so at most one snapshot per pending edit, plus one already in flight, can predate the chain: a palette
  // that keeps predating it was refused, and the server's stands.
  Verdict observe(const uuids::uuid& terrain, const uint64_t snapshotHash)
  {
    const auto it = m_chains.find(terrain);
    if (it == m_chains.end())
    {
      return Verdict::adopt;
    }

    Chain& chain = it->second;
    const auto confirmedTo = std::find_if(chain.steps.rbegin(), chain.steps.rend(),
                                          [snapshotHash](const Step& step) { return step.toHash == snapshotHash; });

    if (confirmedTo != chain.steps.rend())
    {
      chain.steps.erase(chain.steps.begin(), confirmedTo.base());
      chain.staleSeen = 0;

      if (chain.steps.empty())
      {
        m_chains.erase(it);
        return Verdict::confirmed;
      }

      return Verdict::keepLocal;
    }

    const bool predates = std::ranges::any_of(chain.steps, [snapshotHash](const Step& step) {
      return step.fromHash == snapshotHash;
    });

    if (predates && chain.staleSeen <= chain.steps.size())
    {
      ++chain.staleSeen;
      return Verdict::keepLocal;
    }

    m_chains.erase(it);
    return Verdict::replaced;
  }

private:
  struct Step {
    uint64_t fromHash = 0;
    uint64_t toHash = 0;
  };

  struct Chain {
    std::vector<Step> steps;
    size_t staleSeen = 0;
  };

  std::map<uuids::uuid, Chain> m_chains;
};

#endif //TERRAINPALETTEPENDING_H
