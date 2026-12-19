#include "scenes.h"

#include <string_view>

#include "entt/entity/entity.hpp"
#include "orion/entity/components/render.h"
#include "orion/entity/components/scene.h"
#include "orion/entity/components/script.h"
#include "simdjson/error.h"

void SceneLoader::initializePrefabs(SCENE_LOADER_STATE* SLS) {
  // ------------ Cube ------------
  Primitive cube = primitives::cube();
  StaticMesh cube_sm = StaticMesh{
      .name = "Test",
      .vertices = cube.vertices,
      .indices = cube.indices,
  };
  Resource<StaticMesh> handle = SLS->staticMeshRegistry->insert(cube_sm);
  SLS->BITs = BUILT_IN_TYPES{.MESHES = {.CUBE = handle}};
  // TODO: Capsule, and Sphere
}
void SceneLoader::addComponents(entt::registry* entreg, SCENE_LOADER_STATE* SLS,
                                const entt::entity& ent,
                                simdjson::dom::object obj) {
  for (auto field : obj) {
    std::string_view key = field.key;
    if (key == "transform") {
      handleTransformComponent(entreg, SLS, ent, field.value);
    } else if (key == "staticmesh") {
      handleStaticMeshComponent(entreg, SLS, ent, field.value);
    }

    else if (key == "script") {
      handleScriptComponent(entreg, SLS, ent, field.value);

      // std::string_view path = field.value["path"].value;
      // if (field.value["path"].get_string().get(path) == simdjson::SUCCESS) {
      // OE_LOG(SCENE_LOADER, DEBUG, "Loading script from {} ", path);
      // TODO: Scripting is not hooked into ECS, that must happen before it
      // can be properly read from a scene file
      // }
    } else if (key == "scene") {
      handleSceneComponent(entreg, SLS, ent, field.value);
    } else {
      OE_LOG(SCENE_LOADER, WARN, "Unknown component type: {}", key);
    }
  }
}
/** \verbatim
 * Scene comonent shape looks like this:
 ```json
  "script": {
  "path": "/path/to/script/relative/to/gamedir"
 }
 * Check the scene loader state for a cache hit, otherwise load the new script
 and push it to the registry
 *```
 \endverbatim*/
void SceneLoader::handleScriptComponent(entt::registry* entreg,
                                        SCENE_LOADER_STATE* SLS,
                                        const entt::entity& ent,
                                        simdjson::dom::object obj) {
  // scripting::Script* script;
  std::string_view path;
  if (obj["path"].get_string().get(path) == simdjson::SUCCESS) {
    OE_LOG(CORE, DEBUG, "Found a script path {}", path);
    File script_test;
    std::string fullPath = SLS->appState->assetsPath;
    fullPath.append(path);
    File::resource(fullPath, &script_test);
    scripting::Script script(script_test);

    auto& scriptCmp = entreg->emplace<ScriptComponent>(ent);
    scriptCmp.script = std::move(script);
  }
}

void SceneLoader::handleStaticMeshComponent(entt::registry* entreg,
                                            SCENE_LOADER_STATE* SLS,
                                            const entt::entity& ent,
                                            simdjson::dom::object obj) {
  auto& transform = entreg->get<TransformComponent>(ent);
  StaticMesh* mesh;
  // primitives
  std::string_view primitive_type;
  if (obj["primitive"].get_string().get(primitive_type) == simdjson::SUCCESS) {
    if (primitive_type == "cube") {
      mesh = SLS->staticMeshRegistry->get(SLS->BITs.MESHES.CUBE);
      // TODO: Other primtive support (sphere/capsule)
    } else {
      OE_LOG(SCENE_LOADER, WARN, "Unsupported primitive type {} requested",
             primitive_type);
      return;
    }
  }
  // TODO: Long way away, but this will duplicate the mesh data on the GPU.
  // Fine for now, but you'll want to distinguish between GPU
  // allocated mesh
  // data and transforms when passing stuff around
  RenderObject* test_mesh = SLS->renderer->loadStaticMesh(mesh, &transform);

  auto& renderCmp = entreg->emplace<RenderComponent>(ent);

  renderCmp.handle = test_mesh;
}

void SceneLoader::handleTransformComponent(entt::registry* entreg,
                                           SCENE_LOADER_STATE* SLS,
                                           const entt::entity& ent,
                                           simdjson::dom::object obj) {
  auto& transCmp = entreg->emplace<TransformComponent>(ent);
  transCmp = TransformComponent::from_simdjson(obj);
}

void SceneLoader::handleSceneComponent(entt::registry* entreg,
                                       SCENE_LOADER_STATE* SLS,
                                       const entt::entity& ent,
                                       simdjson::dom::element obj) {
  simdjson::dom::element inner;
  if (auto err = obj.at_key("id").get(inner)) {
    OE_LOG(SCENE_LOADER, WARN, "no 'id' in scene node!");
  } else {
    std::string_view sceneIdView = inner.get_string();
    std::string sceneId{sceneIdView};
    // ------ Deduplication
    if (SLS->sceneTreeLookup.contains(sceneId)) {
      OE_LOG(SCENE_LOADER, WARN, "Duplicate node {}, skipping creation",
             sceneId);
    } else {
      OE_LOG(SCENE_LOADER, DEBUG, "New node {}", sceneId);
      SLS->sceneTreeLookup.insert({sceneId, ent});
      SceneComponent& sceneCmp = entreg->emplace<SceneComponent>(ent);
      // Scene declared hierachy -- translated later into ECS IDs
      std::string_view parent;
      simdjson::dom::array childrenArr;
      if (obj["children"].get_array().get(childrenArr) == simdjson::SUCCESS) {
        for (simdjson::dom::element childEl : childrenArr) {
          std::string_view childSv;
          if (childEl.get_string().get(childSv) == simdjson::SUCCESS) {
            sceneCmp.sceneChildren.emplace(childSv);
          } else {
            OE_LOG(SCENE_LOADER, WARN, "child entry not a string, skipping");
          }
        }
      }
      if (obj.at_key("parent").get(parent) == simdjson::SUCCESS) {
        sceneCmp.sceneParent = parent;
      }
    }
  }
}

bool SceneLoader::validate(const std::string_view& content) {
  simdjson::padded_string padded(content);
  simdjson::ondemand::parser parser;
  // OE_LOG(SCENE_LOADER, INFO, "Raw scene file: {}", content);

  simdjson::ondemand::document scene;
  auto error = parser.iterate(padded).get(scene);

  if (error != simdjson::SUCCESS) {
    OE_LOG(SCENE_LOADER, ERROR, "JSON parse failed: {}",
           simdjson::error_message(error));
    return false;
  }
  auto scene_name = scene["sceneName"].get_string();
  if (scene_name.error() != simdjson::SUCCESS) {
    OE_LOG(SCENE_LOADER, ERROR, "Missing 'sceneName' or wrong type: {}",
           simdjson::error_message(scene_name.error()));
    return false;  // Return false, don't throw!
  }

  // Check entities field exists and is an array
  auto entities_result = scene["entities"].get_array();
  if (entities_result.error() != simdjson::SUCCESS) {
    OE_LOG(SCENE_LOADER, ERROR, "Missing 'entities' or wrong type: {}",
           simdjson::error_message(entities_result.error()));
    return false;  // Return false, don't throw!
  }

  return true;
}

void SceneLoader::parse(AppState* appState, entt::registry* entreg,
                        Renderer* renderer, std::string_view data) {
  simdjson::padded_string padded(data);

  if (!validate(data)) {
    OE_LOG(SCENE_LOADER, WARN, "Scene load found no valid nodes!");
    return;
  }
  simdjson::dom::parser parser;
  simdjson::dom::element root;  // <- element, not document

  // ------------- Parse initial scene ------------
  auto error = parser.parse(padded).get(root);
  if (error != simdjson::SUCCESS) {
    OE_LOG(SCENE_LOADER, ERROR, "JSON parse failed: {}",
           simdjson::error_message(error));
    return;
  }

  // ----------- Set up for building scene nodes ------------

  SCENE_LOADER_STATE SLS;
  SLS.appState = appState;
  SLS.staticMeshRegistry = new AssetRegistry<StaticMesh>();
  initializePrefabs(&SLS);
  SLS.renderer = renderer;

  auto entities_result = root["entities"].get_array();
  for (auto entity : entities_result) {
    entt::entity ent = entreg->create();
    auto obj = entity.get_object();
    if (obj.error() != simdjson::SUCCESS) {
      OE_LOG(SCENE_LOADER, WARN, "Entity is not an object");
      continue;
    }

    auto components = entity["components"].get_array();
    if (components.error() != simdjson::SUCCESS) {
      OE_LOG(SCENE_LOADER, ERROR, "components: {}",
             simdjson::error_message(components.error()));
      continue;
    }

    for (auto item : components) {
      simdjson::dom::object ent_obj;
      if (auto err = item.get_object().get(ent_obj)) {
        OE_LOG(SCENE_LOADER, ERROR, "component not an object: {}",
               simdjson::error_message(err));
        continue;
      }
      addComponents(entreg, &SLS, ent, ent_obj);
    }
  }
  // -------- Tree is parsed, special pass to build scene node hierarchy
  entt::view<entt::get_t<SceneComponent>> sceneView =
      entreg->view<SceneComponent>();

  for (const auto& entity : sceneView) {
    auto& sceneCmp = sceneView.get<SceneComponent>(entity);
    OE_LOG(SCENE_LOADER, DEBUG,
           "Resolution pass: ent {} sceneParent='{}' (len {})",
           entt::to_integral(entity), sceneCmp.sceneParent,
           sceneCmp.sceneParent.size());
    // Find parent

    if (!sceneCmp.sceneParent.empty()) {
      auto parentEnt = SLS.sceneTreeLookup[sceneCmp.sceneParent];
      OE_LOG(SCENE_LOADER, DEBUG, "Found {} parent for {} ent",
             entt::to_integral(parentEnt), entt::to_integral(entity));
      sceneCmp.parent = parentEnt;
      auto& hiearchyDepth = entreg->emplace<Scene::HierarchyDepth>(entity);
      hiearchyDepth.depth = 1;
    } else {
      auto& hiearchyDepth = entreg->emplace<Scene::HierarchyDepth>(entity);
      hiearchyDepth.depth = 0;
    }
    for (const auto& sceneChild : sceneCmp.sceneChildren) {
      OE_LOG(SCENE_LOADER, DEBUG, "Found {} child for {} ent", sceneChild,
             entt::to_integral(entity));

      sceneCmp.children.emplace(SLS.sceneTreeLookup[sceneChild]);
    }
  }
}
