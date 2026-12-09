#ifndef ORION_ENTITY_COMPONENTS_TRANSFORM_H_
#define ORION_ENTITY_COMPONENTS_TRANSFORM_H_

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include "orion/util/logger.h"
#include "simdjson.h"

DECLARE_LOG_CATEGORY(TRANSFORM_CMPNT);
class TransformComponent {
 public:
  bool dirty = false;
  glm::mat4 worldMatrix{1.0F};
  glm::mat4 localMatrix{1.0F};

  glm::vec3 localposition{0.0F};
  glm::vec3 localrotation{0.0F};
  glm::vec3 localscale{1.0F};

  void updateLocalMatrix() {
    localMatrix = glm::translate(glm::mat4(1.0F), localposition) *
                  glm::mat4_cast(glm::quat(localrotation)) *
                  glm::scale(glm::mat4(1.0F), localscale);
    // TODO: BAD! NOT RIGHT! needs a 'parent' world passed in somewhere else.
    worldMatrix = glm::mat4{1.0F} * localMatrix;
  };

  static TransformComponent from_simdjson(simdjson::dom::object obj) {
    TransformComponent cmp;
    simdjson::dom::object pos = obj["position"];
    if (obj["position"].get_object().get(pos) != simdjson::SUCCESS) {
      OE_LOG(TRANSFORM_CMPNT, WARN, "transform has no position");
      return cmp;
    }
    double xcord = 0;
    double ycord = 0;
    double zcord = 0;
    if (auto err = pos["x"].get_double().get(xcord)) {
      OE_LOG(TRANSFORM_CMPNT, ERROR, "x: {}", simdjson::error_message(err));
    }
    if (auto err = pos["y"].get_double().get(ycord)) {
      OE_LOG(TRANSFORM_CMPNT, ERROR, "y: {}", simdjson::error_message(err));
    }
    if (auto err = pos["z"].get_double().get(zcord)) {
      OE_LOG(TRANSFORM_CMPNT, ERROR, "z: {}", simdjson::error_message(err));
    }
    cmp.localposition = {xcord, ycord, zcord};
    OE_LOG(TRANSFORM_CMPNT, DEBUG, "parsed position {} {} {}", xcord, ycord,
           zcord);
    cmp.updateLocalMatrix();

    return cmp;
  }
};

#endif  // ORION_ENTITY_COMPONENTS_TRANSFORM_H_
