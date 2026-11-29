#ifndef TERRAINPALETTEPENDING_H
#define TERRAINPALETTEPENDING_H

#include <terrain/TerrainPalette.h>
#include <terrain/TerrainPaletteAnswer.h>
#include <terrain/TerrainStore.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <utility>
#include <vector>
#include <uuid.h>

// The terrain palette edits this editor has sent and the server has not answered yet, per terrain, with no ImGui.
// The editor applies a palette edit locally before sending it, so a snapshot already in flight can carry the palette
// from before the edit. While an edit is unanswered every snapshot's palette for that terrain is replaced by the
// local one, so the next edit is made from the palette the server will hold. The server answers every such edit in
// order (terrain::PaletteAnswer), after the snapshot the edit caused: an accepted edit is dropped from the queue, and
// a refused one makes the server's latest snapshot palette the local one again.
class TerrainPalettePending {
public:
  enum class Outcome {
    none,     // the answer matches nothing this editor is waiting for
    accepted, // the edit is confirmed
    refused,  // the server's palette replaced the local one
    doomed    // the answer to an edit made from a palette already given up: nothing to do
  };

  // A snapshot with this many palette edits still unanswered drops them: the answer is never coming.
  static constexpr size_t maxSnapshotsUnanswered = 64;

  struct Held {
    uuids::uuid terrain;
    std::vector<terrain::TerrainMaterial> palette;
  };

  // A palette edit that was just sent, naming the palette hashes it was sent with. before is the palette the editor
  // held, which stands as the server's until a snapshot says otherwise.
  void record(const terrain::PaletteAnswer& sent, const std::vector<terrain::TerrainMaterial>& before)
  {
    Chain& chain = m_chains[sent.terrain];

    if (chain.queue.empty())
    {
      chain.server = before;
      chain.serverKnown = false;
      chain.snapshots = 0;
    }

    chain.queue.push_back({ sent.fromHash, sent.toHash, false });
  }

  [[nodiscard]] bool pending(const uuids::uuid& terrain) const
  {
    return m_chains.contains(terrain);
  }

  void clear()
  {
    m_chains.clear();
  }

  // The local palettes of the terrains that have an edit the server still owes an answer for, taken before a snapshot
  // is applied.
  [[nodiscard]] std::vector<Held> hold(const terrain::TerrainStore& store) const
  {
    std::vector<Held> held;

    for (const auto& [terrain, chain] : m_chains)
    {
      const auto* description = store.description(terrain);
      if (description && chain.live())
      {
        held.push_back({ terrain, description->palette });
      }
    }

    return held;
  }

  // After a snapshot is applied to the store: remembers each pending terrain's palette as the server's, then puts
  // back the held local palettes. A snapshot of another project load forgets everything. Returns the terrains whose
  // edits went unanswered for maxSnapshotsUnanswered snapshots, which now hold the server's palette.
  std::vector<uuids::uuid> reconcile(terrain::TerrainStore& store, const std::vector<Held>& held,
                                     const bool sameProject)
  {
    std::vector<uuids::uuid> abandoned;

    if (!sameProject)
    {
      clear();
      return abandoned;
    }

    for (auto it = m_chains.begin(); it != m_chains.end();)
    {
      const auto* description = store.description(it->first);
      if (!description)
      {
        it = m_chains.erase(it);
        continue;
      }

      it->second.server = description->palette;
      it->second.serverKnown = true;

      if (++it->second.snapshots > maxSnapshotsUnanswered)
      {
        abandoned.push_back(it->first);
        it = m_chains.erase(it);
        continue;
      }

      ++it;
    }

    for (const Held& item : held)
    {
      if (const auto* description = store.description(item.terrain); description && pending(item.terrain))
      {
        auto kept = *description;
        kept.palette = item.palette;
        store.applyDescription(kept);
      }
    }

    return abandoned;
  }

  // The server's answer to the oldest unanswered edit; an answer naming other hashes is none, and changes nothing.
  // A refusal of a current edit puts the server's palette in the
  // store and gives up every edit queued behind it, since they were made from the refused palette.
  Outcome answer(terrain::TerrainStore& store, const terrain::PaletteAnswer& answer)
  {
    const auto it = m_chains.find(answer.terrain);
    if (it == m_chains.end())
    {
      return Outcome::none;
    }

    Chain& chain = it->second;
    const Entry front = chain.queue.front();
    if (front.fromHash != answer.fromHash || front.toHash != answer.toHash)
    {
      return Outcome::none;
    }

    chain.queue.pop_front();
    chain.snapshots = 0;

    Outcome outcome = Outcome::doomed;

    if (!front.doomed)
    {
      outcome = answer.accepted ? Outcome::accepted : Outcome::refused;
    }

    if (outcome == Outcome::refused)
    {
      for (Entry& entry : chain.queue)
      {
        entry.doomed = true;
      }
    }

    if (outcome == Outcome::refused || (outcome == Outcome::accepted && !chain.live()))
    {
      adoptServerPalette(store, answer.terrain, chain);
    }

    if (chain.queue.empty())
    {
      m_chains.erase(it);
    }

    return outcome;
  }

private:
  struct Chain;

  static void adoptServerPalette(terrain::TerrainStore& store, const uuids::uuid& terrain, const Chain& chain)
  {
    if (const auto* description = chain.serverKnown ? store.description(terrain) : nullptr)
    {
      auto adopted = *description;
      adopted.palette = chain.server;
      store.applyDescription(adopted);
    }
  }

  struct Entry {
    uint64_t fromHash = 0;
    uint64_t toHash = 0;
    bool doomed = false;
  };

  struct Chain {
    std::deque<Entry> queue;
    std::vector<terrain::TerrainMaterial> server;
    bool serverKnown = false;
    size_t snapshots = 0;

    [[nodiscard]] bool live() const
    {
      return std::ranges::any_of(queue, [](const Entry& entry) { return !entry.doomed; });
    }
  };

  std::map<uuids::uuid, Chain> m_chains;
};

#endif //TERRAINPALETTEPENDING_H
