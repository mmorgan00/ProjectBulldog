// Copyright 2025 Max Morgan

#ifndef ORION_CORE_ENGINE_TYPES_H_
#define ORION_CORE_ENGINE_TYPES_H_
#include <simdjson.h>

#include <string>

#include "simdjson/error.h"

constexpr int MAX_CONCURRENT_FRAMES = 2;

typedef struct AppState {
  std::string appName;
  std::string graphicsAPI;
  std::string assetsPath;

  void build(simdjson::ondemand::document& data,
             const std::string& srcAssetsPath) {
    this->assetsPath = srcAssetsPath;
    auto appNameValue = data["appName"].get_string();
    if (appNameValue.error() == simdjson::SUCCESS) {
      this->appName = appNameValue.value();
    } else {
      throw std::runtime_error("Failed to parse appName or it is not a string");
    }

    auto graphicsAPIValue = data["graphicsAPI"].get_string();
    if (graphicsAPIValue.error() == simdjson::SUCCESS) {
      this->graphicsAPI = graphicsAPIValue.value();
    } else {
      throw std::runtime_error(
          "Failed to parse graphicsAPI or it is not a string");
    }
  }
} AppState;

#endif  // ORION_CORE_ENGINE_TYPES_H_
