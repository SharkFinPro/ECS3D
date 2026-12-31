#ifndef PLAYERSESSION_H
#define PLAYERSESSION_H

#include "ScriptRunner.h"
#include <MotionSegments.h>
#include <ObjectIds.h>
#include <Replication.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AssetRegistry;
class ComponentRegistry;
class ObjectManager;
class ProjectPacker;
class SceneManager;

namespace net {
  class Message;
  class NetClient;
}

namespace terrain {
  class TerrainStore;
}

namespace testplayer {

// The replicated project of one joined player, and the input it sends, without a window.
class PlayerSession {
public:
  explicit PlayerSession(std::shared_ptr<net::NetClient> client, bool editor = false);
  ~PlayerSession();

  PlayerSession(const PlayerSession&) = delete;
  PlayerSession& operator=(const PlayerSession&) = delete;

  // Joins the server and plays the script. False, having logged why, when the join or an expectation fails or
  // the connection drops.
  [[nodiscard]] bool play(const std::string& host, int port, std::vector<Command> commands);

private:
  std::shared_ptr<net::NetClient> m_client;
  bool m_editor = false;
  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  std::shared_ptr<AssetRegistry> m_assetRegistry;
  std::shared_ptr<SceneManager> m_sceneManager;
  std::shared_ptr<terrain::TerrainStore> m_terrainStore;
  std::shared_ptr<ProjectPacker> m_packer;

  ViewObjectIds m_objectIds;
  ViewMotion m_motion;

  uint64_t m_joinNonce = 0;
  int m_slot = -1;
  bool m_hasSnapshot = false;
  int m_soundsHeard = 0;
  std::optional<replication::InputStatePayload> m_sentInput;

  [[nodiscard]] bool join(const std::string& host, int port);
  [[nodiscard]] bool run(ScriptRunner& runner);
  void receive();
  void receiveMessage(const net::Message& message);
  void applyToScene(const net::Message& message);
  void applyStateDelta(const ObjectManager& objects, const net::Message& message);
  [[nodiscard]] View view() const;
  void sendInput(ScriptRunner& runner);
  void sendCommands(ScriptRunner& runner);
  void sendEditorCommand(const Command& command) const;
};

}

#endif //PLAYERSESSION_H
