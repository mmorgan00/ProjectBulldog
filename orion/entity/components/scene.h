#ifndef ORION_ENTITY_COMPONENTS_SCENE_H_
#define ORION_ENTITY_COMPONENTS_SCENE_H_

#include <unordered_set>

#include "entt/entity/fwd.hpp"
#include "entt/entt.hpp"

class SceneComponent {
 public:
  // Technically optional, but very helpful for a GUI display tree later
  std::string name;
  // What the scene file passes in, for identifying as the tree is built
  std::string sceneId;
  std::string sceneParent;
  std::unordered_set<std::string> sceneChildren;
  // ------ ECS identifiers
  entt::entity parent{entt::null};
  std::unordered_set<entt::entity> children;
};
namespace Scene {
void applyTransform(entt::registry& reg, entt::entity ent,
                    const glm::mat4& parentWorld);
struct HierarchyDepth {
  std::uint32_t depth;
};
}  // namespace Scene
#endif  // ORION_ENTITY_COMPONENTS_SCENE_H_
