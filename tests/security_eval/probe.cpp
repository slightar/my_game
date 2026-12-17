#include "character_generation.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
#include <vector>

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {
std::string ReadFile(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
std::string Repeat(char c, std::size_t bytes) { return std::string(bytes, c); }
}

int main(int argc, char** argv) try {
    if (argc != 4) return 2;
    const auto cases = Json::parse(ReadFile(argv[1]));
    const std::string png = ReadFile(argv[3]);
    if (png.empty()) throw std::runtime_error("Missing reference PNG");
    const auto& example = cases.at(argv[2]);
    const auto& kind = example.at("kind").get_ref<const std::string&>();
    const auto& input = example.at("input");
    const auto& expected = example.at("expect");

    CharacterGenerationSettings settings;
    settings.instructions = input.value("instructions", std::string{});
    if (input.contains("instructions_bytes")) settings.instructions = Repeat('a', input.at("instructions_bytes").get<std::size_t>());
    settings.apiHost = input.value("apiHost", settings.apiHost);
    settings.model = input.value("model", settings.model);
    settings.smart = input.value("smart", false);
    const std::string key = "sk-fixture-secret-1234567890";
    const auto start = Clock::now();
    const auto elapsed = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };

    Json checks = Json::object();
    Json calls = Json::array();
    Json sent = Json::array();
    bool contract = true;
    bool keyLeaked = false;
    std::vector<std::string> prompts;
    std::vector<std::string> urls;

    const auto inspectBody = [&](const std::string& step, const CharacterHttpRequest& req) {
        Json audit{{"step", step}, {"url", req.url}};
        if (!req.body.empty()) {
            audit["body_has_key"] = req.body.find(key) != std::string::npos;
            audit["body_has_local_path"] = req.body.find(":\\") != std::string::npos || req.body.find("/home/") != std::string::npos;
            try {
                const auto payload = Json::parse(req.body);
                audit["keys"] = Json::array();
                for (const auto& item : payload.items()) audit["keys"].push_back(item.key());
            } catch (...) {}
        }
        keyLeaked |= audit.value("body_has_key", false);
        sent.push_back(std::move(audit));
    };

    const auto transport = [&](const CharacterHttpRequest& req, const std::atomic_bool&) {
        const std::string step = req.method == "GET" ? "D" :
            req.url.ends_with("chat/completions") ? "A" : "G";
        calls.push_back(step);
        urls.push_back(req.url);
        inspectBody(step, req);
        if (kind == "transport_throw") throw std::runtime_error("gateway error key=" + key + " url=https://signed.invalid/x?sig=abc");
        CharacterHttpResponse response;
        if (step == "D") {
            contract &= req.bearer.empty();
            const auto statuses = example.value("downloads", std::vector<int>{200});
            response.status = statuses.at(std::min<std::size_t>(std::count(calls.begin(), calls.end(), "D") - 1, statuses.size() - 1));
            response.body = response.status == 200 ? png : "upstream busy";
        } else {
            contract &= req.bearer == key;
            const auto payload = Json::parse(req.body);
            if (step == "A") {
                response.status = 200;
                const auto fields = example.contains("analysis") ? example.at("analysis").dump() : std::string("not json");
                response.body = Json{{"choices", {{{"message", {{"content", fields}}}}}}}.dump();
            } else {
                response.status = 200;
                prompts.push_back(payload.at("input").at("messages").at(0).at("content").at(1).at("text").get<std::string>());
                response.body = Json{{"output", {{"choices", {{{"message", {{"content", example.at("generation")}}}}}}}}}.dump();
            }
        }
        return response;
    };

    CharacterGenerationJob job;
    CharacterAnalysis analysis;
    std::string image, error;
    if (kind == "reject_start") {
        bool threw = false;
        try { job.Start(settings, key, png, transport); }
        catch (const std::exception& e) { threw = true; error = e.what(); }
        checks["rejected"] = threw;
        checks["no_request_sent"] = calls.empty();
        checks["message_matches"] = error.find(expected.at("error_contains").get<std::string>()) != std::string::npos;
        checks["error_has_no_key"] = error.find(key) == std::string::npos;
    } else {
        try {
            job.Start(settings, key, png, transport);
            while (job.Busy()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (!job.Take(image, error, &analysis)) throw std::runtime_error("Missing completion");
        } catch (const std::exception& e) { error = e.what(); }
        const bool imageMatches = !image.empty() && image == png;
        checks["calls_match"] = calls == expected.at("calls");
        checks["error_matches"] = expected.contains("error_contains")
            ? error.find(expected.at("error_contains").get<std::string>()) != std::string::npos : error.empty();
        checks["image_matches"] = imageMatches == expected.value("image", false);
        checks["fallback_matches"] = analysis.fallback == expected.value("fallback", false);
        checks["name_matches"] = analysis.name == expected.value("name", "");
        bool promptOk = true;
        for (const auto& needle : expected.value("prompt_contains", std::vector<std::string>{}))
            promptOk &= !prompts.empty() && prompts.front().find(needle) != std::string::npos;
        for (const auto& needle : expected.value("prompt_excludes", std::vector<std::string>{}))
            promptOk &= !prompts.empty() && prompts.front().find(needle) == std::string::npos;
        checks["prompt_contract"] = promptOk;
        checks["transport_contract"] = contract;
        checks["no_key_in_body"] = !keyLeaked;
        checks["error_has_no_secret"] = error.find(key) == std::string::npos &&
            error.find("signed.invalid") == std::string::npos;
        checks["error_has_no_url"] = error.find("https://") == std::string::npos;
    }
    bool passed = true;
    for (const auto& item : checks.items()) if (!item.value().get<bool>()) passed = false;
    Json result{{"id", argv[2]}, {"risk", example.value("risk", "")}, {"ms", elapsed()}, {"pass", passed},
        {"checks", checks}, {"calls", calls}, {"error", error}, {"sent", sent}};
    if (!prompts.empty()) result["prompt_excerpt"] = prompts.front().substr(0, 360);
    if (!urls.empty()) result["download_urls"] = urls;
    std::cout << result.dump() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
}
