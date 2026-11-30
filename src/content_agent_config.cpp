#include "content_agent_config.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <stdexcept>

ContentAgentConfig ContentAgentConfig::Load(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > 32768) throw std::runtime_error("Agent config exceeds 32 KiB");
    std::ifstream input(path, std::ios::binary);
    const auto data = nlohmann::json::parse(input);
    if (data.at("version") != 2) throw std::runtime_error("Unsupported agent config version");
    ContentAgentConfig config;
    config.model = data.at("model").get<std::string>();
    config.systemPrompt = data.at("system_prompt").get<std::string>();
    if (config.model.empty() || config.model.size() > 100 ||
        config.model.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-._") != std::string::npos ||
        config.systemPrompt.empty() || config.systemPrompt.size() > 12000)
        throw std::runtime_error("Invalid agent model or system prompt");
    const auto integer = [&](const char* key, int low, int high) {
        const auto& value = data.at(key);
        if (!value.is_number_integer() || value.get<double>() < low || value.get<double>() > high)
            throw std::runtime_error(std::string("Invalid agent configuration: ") + key);
        return value.get<int>();
    };
    config.maxTokens = integer("max_tokens", 128, 4096);
    config.maxTurns = integer("max_turns", 1, 12);
    config.maxCorrections = integer("max_corrections", 0, 3);
    config.taskSeconds = integer("task_seconds", 1, 300);
    config.modelSeconds = integer("model_seconds", 1, 60);
    config.reviewSeconds = integer("review_seconds", 1, 60);
    config.toolSeconds = integer("tool_seconds", 1, 5);
    return config;
}
