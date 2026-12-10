#include "scene.h"

#include "entt/entity/registry.hpp"
#include "orion/entity/components/transform.h"

void Scene::applyTransform(entt::registry& reg, entt::entity ent,
                           const glm::mat4& parentWorld) {
  auto& transCmp = reg.get<TransformComponent>(ent);
  const auto& sceneCmp = reg.get<SceneComponent>(ent);

  transCmp.updateLocalMatrix();
  transCmp.worldMatrix = parentWorld * transCmp.localMatrix;
  transCmp.dirty = false;
  auto sceneView = reg.view<SceneComponent>();
  for (auto child : sceneCmp.children) {
    applyTransform(reg, child, transCmp.worldMatrix);
  }
}
