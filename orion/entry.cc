#ifndef ORION_ENTRY_CC_
#define ORION_ENTRY_CC_

#include "orion/entry.h"

#include "SDL_events.h"
#include "orion/core/asset_registry.h"
#include "orion/core/render_engines/vulkan/vulkan_engine.h"
#include "orion/core/renderer.h"
#include "orion/core/resource_types/static_mesh.h"
#include "orion/core/scripting.h"
#include "orion/entity/camera.h"
#include "orion/entity/components/render.h"
#include "orion/entity/components/scene.h"
#include "orion/entity/components/script.h"
#include "orion/entity/components/transform.h"
#include "orion/util/logger.h"
#include "orion/util/scenes.h"
#include "simdjson/error.h"

void init_test_cube(AssetRegistry<StaticMesh>* assreg, Renderer* renderer,
                    entt::registry* entreg) {
  DECLARE_LOG_CATEGORY(ENGINE_TEST);
  Primitive cube = primitives::cube();
  StaticMesh cube_sm = StaticMesh{
      .name = "Test",
      .vertices = cube.vertices,
      .indices = cube.indices,
  };
  Resource<StaticMesh> handle = assreg->insert(cube_sm);

  entt::entity entity = entreg->create();
  auto& transform = entreg->emplace<TransformComponent>(entity);
  auto& render_cmp = entreg->emplace<RenderComponent>(entity);
  RenderObject* test_mesh =
      renderer->loadStaticMesh(assreg->get(handle), &transform);

  render_cmp.handle = test_mesh;
}

int main(void) {
  DECLARE_LOG_CATEGORY(ENGINE);
  try {
    OE_LOG(ENGINE, INFO, "ORION STARTING");

    AppState state;

    // Load config

    simdjson::ondemand::parser parser;
    auto json = simdjson::padded_string::load(ENGINE_CONFIG_PATH);
    if (json.error() != simdjson::SUCCESS) {
      OE_LOG(ENGINE, ERROR, "Could not load config: {}", ENGINE_CONFIG_PATH);
      return 1;
    }
    simdjson::ondemand::document config = parser.iterate(json);
    std::string_view graphicsAPI_sv = config["graphicsAPI"].get_string();
    std::string graphicsAPI = std::string(graphicsAPI_sv);

    try {
      state.build(config, ENGINE_ASSETS_PATH);
    } catch (std::runtime_error& err) {
      OE_LOG(ENGINE, FATAL, "Failed to build config. Quitting...");
      std::cerr << "Error :" << err.what() << "\n";
    }

    entt::registry registry;
    scripting::Runtime runtime;

    runtime.initialize(&registry);
    Camera mainCamera;
    std::string demoScene = "/scenes/demo.oes";

    mainCamera.velocity = glm::vec3(0.F);
    const glm::vec3 cam_init_pos = glm::vec3({0.0F, 0.F, 5.F});
    mainCamera.position = cam_init_pos;

    const float starting_pitch = -0.5F;
    mainCamera.pitch = starting_pitch;
    mainCamera.yaw = -1.0F;

    OE_LOG(ENGINE, INFO, "{}", state.appName);
    OE_LOG(ENGINE, INFO, "Running using {}", graphicsAPI);

    // ------------- MODULE S ----------------------
    Renderer renderer;
    renderer.init(state);
    renderer.set_camera(&mainCamera);

    // Call game code initialization
    OE_init();

    SceneLoader::parseFromFilePath(&state, &registry, &renderer,
                                   state.assetsPath + demoScene);

    // ------------- ECS VIEWS ----------------------
    auto render_view = registry.view<RenderComponent>();
    auto script_view = registry.view<ScriptComponent>();
    auto transform_view = registry.view<TransformComponent>();
    registry.sort<Scene::HierarchyDepth>(
        [](const auto& lhs, const auto& rhs) { return lhs.depth < rhs.depth; });
    auto scene_view = registry.view<SceneComponent, Scene::HierarchyDepth>();
    // ---------------------------------------------
    File script_test;
    File::resource(state.assetsPath + "/scripts/demo.oscr", &script_test);
    scripting::Script testingScript(script_test);
    // scripting::ScriptComponent test_scriptable;

    bool bQuit = false;
    // bool resize_requested = false;
    auto last_frame_time = std::chrono::high_resolution_clock::now();
    SDL_Event event;
    float elapsed = 0.0F;
    while (!bQuit) {
      const auto current_time = std::chrono::high_resolution_clock::now();
      const auto delta =
          std::chrono::duration<float>(current_time - last_frame_time);
      float delta_time = delta.count();  // seconds as a flot
      last_frame_time = current_time;
      elapsed += delta_time;
      OE_update(delta_time);
      // Handle events on queue
      while (SDL_PollEvent(&event) != 0) {
        // close the window when user alt-f4s or clicks the X button
        if (event.type == SDL_QUIT) {
          bQuit = true;
        };
        // TODO: Camera controls from scripting
        // mainCamera.handleInputEvent(event);

        // TODO: Handle from scripting
        // Handle keypress
        if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE) {
          OE_LOG(ENGINE, INFO, "Quitting...");
          bQuit = true;
        }
      }
      // TODO: Should be scriptable view, and not derived off just the scene
      // root
      for (entt::entity entity : script_view) {
        const auto& scriptCmp = script_view.get<ScriptComponent>(entity);
        for (int i = 0; i < scriptCmp.script.nodes.size(); i++) {
          scripting::EvalContext eval_ctx{
              .self = entity,
              .delta_time = delta_time,
              .elapsed_time = elapsed,
          };

          runtime.eval(scriptCmp.script.nodes[i], eval_ctx);
        }
      }

      // Traverse the Scene Tree and update transforms
      for (entt::entity entity : scene_view) {
        const auto& scene = scene_view.get<SceneComponent>(entity);
        if (scene.parent == entt::null) {
          Scene::applyTransform(registry, entity, glm::mat4{1.0F});
        }
      }

      engine::DrawContext dctx{
          .OpaqueSurfaces = {},
          .TransparentSurfaces = {},
      };

      for (entt::entity entity : render_view) {
        auto& render_cmp = render_view.get<RenderComponent>(entity);
        dctx.OpaqueSurfaces.push_back(render_cmp.handle);
      }
      renderer.draw(dctx);
    }
    OE_shutdown();
    return 0;
  } catch (const char* message) {
    OE_LOG(ENGINE, FATAL, "{}", message);
    return 1;
  }
}

#endif  // ORION_ENTRY_CC_
