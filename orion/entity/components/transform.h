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
  static TransformComponent from_simdjson(simdjson::ondemand::value obj) {
    TransformComponent c;
    simdjson::ondemand::object pos;
    if (obj["position"].get_object().get(pos) != simdjson::SUCCESS) {
      OE_LOG(TRANSFORM_CMPNT, WARN, "transform has no position");
      return c;
    }
    double x = 0;
    double y = 0;
    double z = 0;
    if (auto e = pos["x"].get_double().get(x)) {
      OE_LOG(TRANSFORM_CMPNT, ERROR, "x: {}", simdjson::error_message(e));
    }
    if (auto e = pos["y"].get_double().get(y)) {
      OE_LOG(TRANSFORM_CMPNT, ERROR, "y: {}", simdjson::error_message(e));
    }
    if (auto e = pos["z"].get_double().get(z)) {
      OE_LOG(TRANSFORM_CMPNT, ERROR, "z: {}", simdjson::error_message(e));
    }
    c.position = {x, y, z};
    OE_LOG(TRANSFORM_CMPNT, DEBUG, "parsed position {} {} {}", x, y, z);
    return c;
  }
};

#endif  // ORION_ENTITY_COMPONENTS_TRANSFORM_H_
