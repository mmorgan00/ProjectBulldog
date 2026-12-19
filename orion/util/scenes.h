#ifndef ORION_UTIL_SCENES_H_
#define ORION_UTIL_SCENES_H_

#include <filesystem>
#include <unordered_map>

#include "entt/entity/fwd.hpp"
#include "orion/core/asset_registry.h"
#include "orion/core/engine_types.h"
#include "orion/core/renderer.h"
#include "orion/core/resource_types/static_mesh.h"
#include "orion/core/scripting.h"
#include "orion/util/filesystem.h"
#include "orion/util/logger.h"

class SceneNode {};

DECLARE_LOG_CATEGORY(SCENE_LOADER);

class SceneLoader {
 private:
  struct BUILT_IN_STATIC_MESH {
    Resource<StaticMesh> CUBE;
  };
  struct BUILT_IN_TYPES {
    BUILT_IN_STATIC_MESH MESHES;
  };
  struct SCENE_LOADER_STATE {
    AssetRegistry<StaticMesh>* staticMeshRegistry{};
    AssetRegistry<scripting::Script>* scriptRegistry{};
    Renderer* renderer{};
    BUILT_IN_TYPES BITs;
    AppState* appState{};
    std::unordered_map<std::string, entt::entity> sceneTreeLookup;
  };

  static void handleScriptComponent(entt::registry* entreg,
                                    SCENE_LOADER_STATE* SLS,
                                    const entt::entity& ent,
                                    simdjson::dom::object obj);

  static void handleSceneComponent(entt::registry* entreg,
                                   SCENE_LOADER_STATE* SLS,
                                   const entt::entity& ent,
                                   simdjson::dom::element obj);
  static void handleTransformComponent(entt::registry* entreg,
                                       SCENE_LOADER_STATE* SLS,
                                       const entt::entity& ent,
                                       simdjson::dom::object obj);
  static void handleStaticMeshComponent(entt::registry* entreg,
                                        SCENE_LOADER_STATE* SLS,
                                        const entt::entity& ent,
                                        simdjson::dom::object obj);
  static void initializePrefabs(SCENE_LOADER_STATE* SLS);
  static void addComponents(entt::registry* entreg, SCENE_LOADER_STATE* SLS,
                            const entt::entity& ent, simdjson::dom::object obj);

 public:
  static bool validate(const std::string_view& content);
  static void parseFromFilePath(AppState* appState, entt::registry* entreg,
                                Renderer* renderer,
                                const std::filesystem::path& path) {
    File scene;
    File::resource(path, &scene);
    std::string scene_str;
    scene.read_text(scene_str);

    parse(appState, entreg, renderer, scene_str);
  }
  static void parse(AppState* appState, entt::registry* entreg,
                    Renderer* renderer, std::string_view data);
};

#endif  // ORION_UTIL_SCENESE_H_
