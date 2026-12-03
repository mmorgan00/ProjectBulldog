#include "scenes.h"

#include "orion/entity/components/render.h"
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
}
void SceneLoader::addComponents(entt::registry* entreg, SCENE_LOADER_STATE* SLS,
                                entt::entity& ent, simdjson::dom::object obj) {
  for (auto field : obj) {
    std::string_view key = field.key;

    OE_LOG(SCENE_LOADER, DEBUG, "Creating component for {}", key);
    if (key == "transform") {
      auto& transCmp = entreg->emplace<TransformComponent>(ent);
      transCmp = TransformComponent::from_simdjson(field.value);
    } else if (key == "staticmesh") {
      auto& transform = entreg->get<TransformComponent>(ent);
      StaticMesh* mesh;
      // primitives
      std::string_view primitive_type;
      if (field.value["primitive"].get_string().get(primitive_type) ==
          simdjson::SUCCESS) {
        OE_LOG(SCENE_LOADER, DEBUG, "Found a primitive");

        if (primitive_type == "cube") {
          mesh = SLS->staticMeshRegistry->get(SLS->BITs.MESHES.CUBE);
          // TODO: Other primtive support (sphere/capsule)
        } else {
          OE_LOG(SCENE_LOADER, WARN, "Unsupported primitive type {} requested",
                 primitive_type);
          continue;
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

    else if (key == "script") {
      // std::string_view path = field.value["path"].value;
      // if (field.value["path"].get_string().get(path) == simdjson::SUCCESS) {
      // OE_LOG(SCENE_LOADER, DEBUG, "Loading script from {} ", path);
      // TODO: Scripting is not hooked into ECS, that must happen before it
      // can be properly read from a scene file
      // }
    } else if (key == "scene") {
      OE_LOG(SCENE_LOADER, DEBUG, "Found a scene");
      handleSceneComponent(entreg, SLS, ent, field.value);
    } else {
      OE_LOG(SCENE_LOADER, WARN, "Unknown component type: {}", key);
    }
  }
}

void SceneLoader::handleSceneComponent(entt::registry* entreg,
                                       SCENE_LOADER_STATE* SLS,
                                       const entt::entity& ent,
                                       simdjson::dom::element obj) {
  simdjson::dom::element inner;
  if (auto err = obj.at_key("id").get(inner)) {
    OE_LOG(SCENE_LOADER, DEBUG, "no 'id' in scene node!");
  } else {
    std::string_view sceneIdView = inner.get_string();
    std::string sceneId{sceneIdView};
    if (SLS->sceneTreeLookup.contains(sceneId)) {
      OE_LOG(SCENE_LOADER, DEBUG, "Duplicate node {}", sceneId);
    } else {
      OE_LOG(SCENE_LOADER, DEBUG, "New node {}", sceneId);
      entt::entity sceneEnt = entreg->create();
      SLS->sceneTreeLookup.insert({sceneId, sceneEnt});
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

void SceneLoader::parse(entt::registry* entreg, Renderer* renderer,
                        std::string_view data) {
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
}
