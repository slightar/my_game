#pragma once

#include <filesystem>
#include <string>

struct ContentAgentConfig {
    std::string model = "qwen3.8-max";
    std::string systemPrompt;
    int maxTokens = 1200;
    int maxTurns = 8;
    int maxCorrections = 2;
    int taskSeconds = 150;
    int modelSeconds = 30;
    int reviewSeconds = 45;
    int toolSeconds = 2;

    static ContentAgentConfig Load(const std::filesystem::path& path);
};
