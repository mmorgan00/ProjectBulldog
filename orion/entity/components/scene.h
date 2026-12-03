#ifndef ORION_ENTITY_COMPONENTS_SCENE_H_
#define ORION_ENTITY_COMPONENTS_SCENE_H_

#include <unordered_set>

#include "entt/entity/fwd.hpp"

class SceneComponent {
  // Technically optional, but very helpful for a GUI display tree later
  std::string name;
  // What the scene file passes in, for identifying as the tree is built
  std::string sceneId;
  entt::entity parent;
  std::unordered_set<entt::entity> children;
};

#endif  // ORION_ENTITY_COMPONENTS_SCENE_H_
