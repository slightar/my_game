#pragma once

#include <nlohmann/json.hpp>
#include <chrono>
#include <functional>
#include <string>
#include "content_agent_config.h"

using ContentDeadline = std::chrono::steady_clock::time_point;

struct ContentAgentHooks {
    std::function<nlohmann::json(const nlohmann::json& messages, ContentDeadline)> askModel;
    std::function<bool(const nlohmann::json& package, ContentDeadline)> confirm;
    std::function<void(const nlohmann::json& package)> save;
    std::function<void(nlohmann::json event)> log;
    std::function<bool()> cancelled;
};

struct ContentAgentResult {
    std::string status;
    unsigned modelTurns = 0;
};

ContentAgentResult RunContentAgent(const std::string& goal, const std::string& taskId,
                                  const ContentAgentHooks& hooks,
                                  const ContentAgentConfig& config = {});
