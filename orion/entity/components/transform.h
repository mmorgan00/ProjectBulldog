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
  glm::vec3 position{0.0F};
  glm::vec3 rotation{0.0F};
  glm::vec3 scale{1.0F};

  glm::mat4 getMatrix() const {
    return glm::translate(glm::mat4(1.0F), position) *
           glm::mat4_cast(glm::quat(rotation)) *
           glm::scale(glm::mat4(1.0F), scale);
  }
  static TransformComponent from_simdjson(simdjson::dom::object obj) {
    TransformComponent cmp;
    simdjson::dom::object pos = obj["position"];
    // if (obj["position"].get_object().get(pos) != simdjson::SUCCESS) {
    //   OE_LOG(TRANSFORM_CMPNT, WARN, "transform has no position");
    //   return c;
    // }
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
    cmp.position = {xcord, ycord, zcord};
    OE_LOG(TRANSFORM_CMPNT, DEBUG, "parsed position {} {} {}", xcord, ycord,
           zcord);
    return cmp;
  }
};

#endif  // ORION_ENTITY_COMPONENTS_TRANSFORM_H_
