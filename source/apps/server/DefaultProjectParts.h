#ifndef DEFAULTPROJECTPARTS_H
#define DEFAULTPROJECTPARTS_H

#include "DefaultShapes.h"
#include <nlohmann/json.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

// The built-in project's shared pieces: the stable asset and prefab uuids and the builders the scenes are
// made from, so a scene in its own file builds objects the same way DefaultProject.cpp does.
namespace defaultproject {

// Stable asset UUIDs for the shared models/textures/script. Object UUIDs are freshly generated each launch (newUUID).
inline const std::string cubeModel = "58034695-0495-4cfb-8f75-90cf24a9073b";
inline const std::string playerModel = "bcf01ddf-e82a-4ed1-90a7-b93b4184f647";
inline const std::string sphereModel = "a4c4a30b-735b-4b1c-9140-19f62ca3c720";
inline const std::string whiteTexture = "a3628d76-f753-4e27-be83-35744d1ac44d";
inline const std::string earthTexture = "2cfcc1b3-86f7-487b-bf37-6255111ab0ca";
inline const std::string earthSpecularTexture = "9e4b3267-a29c-43ac-aca4-ccd06f078f5c";
inline const std::string playerScript = "de114693-8cf3-4123-a308-70dbb2af120f";
inline const std::string capsuleModel = "953f4317-65aa-4eb0-b186-c0b94bec185e";
inline const std::string rampModel = "e77194e0-e50e-4070-aacd-2f5d917b2da7";
inline const std::string planeTileModel = "6a742837-aa60-43fe-a652-32a3d385cde0";
inline const std::string torusModel = "7a1cd753-3775-44a0-858f-27239f8740f5";
inline const std::string cylinderModel = "a383cc8f-ee6e-4373-ae06-f10f85ef159b";
inline const std::string d4Model = "4e4e2499-ff78-43d8-998e-c7cfc149337e";
inline const std::string d8Model = "6539110c-cfb2-4d1e-8888-6dcefc76a66b";
inline const std::string d12Model = "5f4873d6-d2c7-4313-b232-728b949f1dd6";
inline const std::string d20Model = "f810cee9-5c0b-47f6-9943-ae185c0105bd";
inline const std::string hexPrismModel = "dc62625e-9c71-4de3-9a1d-56e6d7ba47c0";
inline const std::string drumModel = "75fac0ef-08ca-4c20-81fa-de5aa9269d50";
inline const std::string gemModel = "ad754062-1662-4446-8aac-aefa926d49b6";
inline const std::string boulderModel = "9d0e47fd-8a6f-4ff9-9614-ddb0c5dddd5a";
inline const std::string gridCheckerTexture = "48ad67dd-957f-4fc9-bd7b-019debffa1d0";
inline const std::string checkerOrangeTexture = "425f3784-74eb-4e09-bfbb-88facfb014d0";
inline const std::string checkerBlueTexture = "05325ffd-75bd-4d76-a50d-7b80e183b081";
inline const std::string paletteRedTexture = "7c8c01db-771f-4048-94c2-004b8d19e7aa";
inline const std::string paletteGreenTexture = "c5eee5e6-9bd0-4f9b-977f-b9220a21a630";
inline const std::string paletteBlueTexture = "66a8a6fc-d151-4567-9ce5-2e17cc675fe0";
inline const std::string paletteYellowTexture = "1d5edebf-57f9-499c-9840-b84a57174422";
inline const std::string paletteOrangeTexture = "ea184ad8-ca64-48cd-b69e-92bcb4649158";
inline const std::string palettePurpleTexture = "8925b024-c923-4839-9e6b-fa67e69e6752";
inline const std::string particleGlowTexture = "4d314556-c013-41cb-a791-a5b0550cbd7f";
inline const std::string particleSparkTexture = "2c8ee38b-757b-460a-829d-56a84cfec637";
inline const std::string particleRingTexture = "68e357ae-7946-450b-bf8d-4030a59ba2b3";
inline const std::string particleLeafTexture = "2f16f640-ccc8-488f-9dad-269f5784d45a";
inline const std::string particleSnowflakeTexture = "4638b4a0-31d6-4800-a325-7e3377f6e58d";
inline const std::string particleBubbleTexture = "b39c3d9e-b139-4156-8715-9509e2bf5bcc";
inline const std::string particleSmoke4x4Texture = "d8cbe940-faf3-483c-b9fb-3a960fea1080";
inline const std::string particleFlame4x4Texture = "0574f7f8-4f79-41e9-acdc-aecb86888e3b";
inline const std::string particleTwinkle2x2Texture = "2dbcf426-5c24-49dd-8ee3-a5e5eaffa156";

inline const std::string welcomeThemeSound = "437d8433-393b-49a9-a869-8f28472cd3e3";
inline const std::string planetHumSound = "fc8bdcf6-cbe1-42f8-a725-a2b24f9630a7";
inline const std::string moonChimesSound = "32c78e92-34df-422f-a3de-38216438e052";
inline const std::string ringHumSound = "d7c9b978-7b88-4adf-a354-5015d6898a97";
inline const std::string portalSwirlSound = "9a101d1f-ac8f-4f03-966b-5554ee44f680";
inline const std::string watcherScanSound = "7006966f-6360-4888-b341-dcd42db50743";
inline const std::string cartRollSound = "30b01292-095f-4f11-92d9-d2c9cef6e7e3";
inline const std::string ballRollSound = "66fdb258-287c-4d17-831c-aa277c4da7ab";
inline const std::string liftMotorSound = "6a45c47e-df88-4c82-8ec1-fde34f030d71";
inline const std::string padBounceSound = "f1134c58-0359-4680-9934-fc2bceeb5cfe";
inline const std::string blockKnockSound = "8815c3f8-3acc-454b-aa3c-4c84c46c4db1";
inline const std::string birdsongSound = "85e9a1b3-0036-43d7-b8b7-2be4b8d6592f";
inline const std::string nightCricketsSound = "7ef2801b-afa9-48c6-8b6a-6585143adf74";

// Friction of the default project's props (blocks, spheres, capsules, library shapes); a body slides on a slope whose
// tangent exceeds it.
inline constexpr float propFriction = 0.5f;

// Stable prefab UUIDs, so a script can spawn one by a uuid it can hardcode (World.spawnPrefab).
inline const std::string blockPrefab = "0a1e5c2d-7b3f-4a91-8c60-1d4e2f6a8b03";
inline const std::string rigidBlockPrefab = "3f8c1a47-92d5-4e08-b1a6-5c7e09f4d2b1";
inline const std::string spherePrefab = "6d2b4f19-08ac-4d73-9e52-b83a1c6f0e47";
inline const std::string playerPrefab = "9c7f0e83-4d16-4b52-a09e-27f5b3d81c6a";
inline const std::string capsulePrefab = "39e415e0-ff7a-475c-b677-72062ce2954a";
inline const std::string cylinderPrefab = "62f97ec2-a58e-4e6d-b9e4-a466dc04669a";
inline const std::string rampPrefab = "1b112469-4331-402e-bc4a-94cd0368ef52";
inline const std::string d4Prefab = "d973cf42-3ef2-4ea6-a4a4-e505fa2d0c17";
inline const std::string d6Prefab = "f02de30b-fa89-400f-b2ba-fbabcd219775";
inline const std::string d8Prefab = "fab33a9c-0c55-488f-b5ab-516cc7558075";
inline const std::string d12Prefab = "c901eb04-d6b1-480b-a556-19f9fba037c7";
inline const std::string d20Prefab = "32cf047d-3fa4-40a5-9dbd-5377aa5bbaa1";
inline const std::string hexPrismPrefab = "cb56959b-90d6-4b14-b2bb-64bc5e3b08f1";
inline const std::string drumPrefab = "41980fde-c3d9-4672-87a3-71d80acdc734";
inline const std::string gemPrefab = "98f4b839-f256-4562-b8ff-266094c98725";
inline const std::string boulderPrefab = "dca2e8d6-7dab-4706-84f2-61da7ad076f1";

// Stable particle effect UUIDs for the samples the scenes play.
inline const std::string fireEffect = "0dc387b9-29f5-403a-bab2-4cdb49aa5f3e";
inline const std::string smokeEffect = "580d3838-1cd4-4c39-b1cb-b084ed4e3979";
inline const std::string sparksEffect = "f862b05d-6536-496c-a975-e210518e8f2e";
inline const std::string debrisEffect = "bb4c7560-d1f1-48fd-b3ef-b7b7ae876699";
inline const std::string torchEffect = "a3749904-a0ec-4c70-b337-6d6ca838c124";
inline const std::string billowingSmokeEffect = "74e8a674-f3d6-42d4-ab1b-0c8f0cf3fabe";
inline const std::string magicTwinklesEffect = "14f62ac1-ec05-4ec8-aa72-30c5ae6d16f7";
inline const std::string stardustEffect = "67e41d9d-e40e-4a12-a61b-83768d016e49";
inline const std::string fallingLeavesEffect = "6f3d9833-7e8b-491b-9749-219636042880";
inline const std::string snowfallEffect = "d7f56171-5337-45e2-aadc-d653d51ac2aa";
inline const std::string bubblesEffect = "c1edc713-0dc6-4abd-96c4-2466e3e00b18";
inline const std::string blastEffect = "84b5d650-dc76-4498-b394-85dc91dadac4";
inline const std::string firefliesEffect = "0f94bb83-c61e-4a35-ae09-2af360fa2c41";
inline const std::string fountainEffect = "168cf042-b720-4660-9627-bf57081ddcf1";
inline const std::string rainEffect = "331e6773-4bf8-459a-8c02-1ff345e9a714";
inline const std::string confettiEffect = "7b73b6fb-fde0-4d98-9839-ab7ac45a44da";
inline const std::string portalSwirlEffect = "5e8879c0-e9b7-4cb6-b60c-3aec70a90e97";
inline const std::string dustPuffsEffect = "58373d5f-4cf6-490f-bd60-2830236c4c60";
inline const std::string kickedDustEffect = "8c60894c-1a74-4b8c-aa63-882315892b22";

// The built-in project's one terrain, generated in memory at server startup.
inline const std::string showcaseTerrain = "5b0c7e42-3f1d-4a86-9e27-c4d81a6f2b95";

// The nine tiles of the Terrain Basin scene in row-major order (row = z index, 0 = south; column = x index,
// 0 = west), so a tile's index is row * 3 + column.
inline const std::array<std::string, 9> basinTerrains = {
  "06f00970-5e9d-4f46-8fc9-51f1ac27877b", "a46bffd8-2665-44c3-b180-77b6b53e882f",
  "a0dd8c5c-e583-4256-a5e5-bc7c5af4e08c", "deac34b9-7acd-4b43-a1a3-e94c2bb48a19",
  "1c6cb664-faed-4599-8e4f-4ba560dd1194", "a3d772a9-d04d-4767-97dc-b5affd06ea04",
  "9874e377-4f4b-4edb-bff8-9bae00724758", "c32229de-67ff-40fa-b1f3-10048adc8423",
  "0b3a83b6-73f4-46c2-a7be-f3f19ad1ce2a"
};

// A library shape and the hull its prefab, model and collider are built from.
struct LibraryShape
{
  std::string name;
  ConvexHull (*hull)();
};

[[nodiscard]] const std::vector<LibraryShape>& libraryShapes();

// The prefab body of a library shape, by name.
[[nodiscard]] const nlohmann::json& libraryBody(const std::string& name);

[[nodiscard]] const nlohmann::json& capsuleBody();
[[nodiscard]] const nlohmann::json& cylinderBody();
[[nodiscard]] const nlohmann::json& rampBody();

[[nodiscard]] std::string newUUID();

[[nodiscard]] nlohmann::json vec(const glm::vec3& v);

[[nodiscard]] nlohmann::json transform(const glm::vec3& position,
                                       const glm::vec3& scale = glm::vec3(1),
                                       const glm::vec3& rotation = glm::vec3(0));

[[nodiscard]] nlohmann::json modelRenderer(const std::string& model, const std::string& texture,
                                           const std::string& specular);

// The collider of a Terrain object: collision and shadows on, naming the terrain asset; no open sides unless a mask of terrain::TerrainSide bits asks.
[[nodiscard]] nlohmann::json terrainCollider(const std::string& terrainUUID, uint8_t openSides = 0);

[[nodiscard]] nlohmann::json makeObject(const std::string& name, nlohmann::json components,
                                        nlohmann::json scripts = nlohmann::json::array());

// A copy of a prefab body with a fresh uuid and the given root transform.
[[nodiscard]] nlohmann::json instanceOf(nlohmann::json body, const glm::vec3& position,
                                        const glm::vec3& scale = glm::vec3(1),
                                        const glm::vec3& rotation = glm::vec3(0));

[[nodiscard]] nlohmann::json withMass(nlohmann::json object, float mass);

[[nodiscard]] nlohmann::json block(const glm::vec3& position, const glm::vec3& scale = glm::vec3(1),
                                   const glm::vec3& rotation = glm::vec3(0));

[[nodiscard]] nlohmann::json rigidBlock(const glm::vec3& position, const glm::vec3& scale,
                                        const glm::vec3& rotation = glm::vec3(0));

[[nodiscard]] nlohmann::json sphere(const glm::vec3& position, const glm::vec3& scale = glm::vec3(1));

[[nodiscard]] nlohmann::json player(const glm::vec3& position, int slot = 0,
                                    const glm::vec3& cameraDirection = glm::vec3(0, 0, -1),
                                    float facingYawDegrees = 0.0f);

// A directional light (placed up the sky for its editor icon), then ranged point and spot lights.
[[nodiscard]] nlohmann::json sun(const glm::vec3& direction, const glm::vec3& color, float ambient, float diffuse,
                                 float specular, float shadowDistance);

// The shipped scenes' warm main light, slanted so shadows read.
[[nodiscard]] nlohmann::json daySun(float shadowDistance);

[[nodiscard]] nlohmann::json pointLight(const glm::vec3& position, const glm::vec3& color, float diffuse,
                                        float specular, float range);

[[nodiscard]] nlohmann::json spotLight(const glm::vec3& position, const glm::vec3& direction, float coneAngle,
                                       const glm::vec3& color, float diffuse, float specular, float range);

// A scene asset: its name, uuid and objects. The builders below return the objects of the built-in scenes.
[[nodiscard]] nlohmann::json scene(const std::string& name, const std::string& uuid, nlohmann::json objects);

[[nodiscard]] nlohmann::json buildScene1();
[[nodiscard]] nlohmann::json buildScene2();
[[nodiscard]] nlohmann::json buildScene3();
[[nodiscard]] nlohmann::json buildFallingBalls();
[[nodiscard]] nlohmann::json buildTerrainShowcase();
[[nodiscard]] nlohmann::json buildTerrainBasin();
[[nodiscard]] nlohmann::json buildParticlesScene();

// The sample effects as particleEffects asset entries: name, uuid and the body ParticleEffect::serialize writes.
[[nodiscard]] nlohmann::json particleEffectAssets();

// An object with only a Transform and a ParticleEmitter that plays the effect from the start.
[[nodiscard]] nlohmann::json emitterObject(const std::string& name, const glm::vec3& position,
                                           const std::string& effect);

// An emitter object that also runs the Explosion starter script, which spawns the effect every fireEvery seconds.
[[nodiscard]] nlohmann::json explosionObject(const std::string& name, const glm::vec3& position, float fireEvery,
                                             const std::string& effect);

// The object renamed, with the ContactEffect starter script added: it plays the effect where a body lands on it and
// along the trail of a body that slides or rolls on it.
[[nodiscard]] nlohmann::json withContactEffect(nlohmann::json object, const std::string& name,
                                               const std::string& effect);

// A static block with no body, tinted by a texture, for an emitter to stand on.
[[nodiscard]] nlohmann::json pedestal(const std::string& name, const glm::vec3& center, const glm::vec3& halfExtents,
                                      const std::string& texture);

// An emitter object with a Spinner script, so an effect in local space turns with it.
[[nodiscard]] nlohmann::json spinningEmitterObject(const std::string& name, const glm::vec3& position,
                                                   const std::string& effect, const glm::vec3& axis,
                                                   float degreesPerSecond);

}

#endif //DEFAULTPROJECTPARTS_H
