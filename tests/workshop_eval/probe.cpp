#include "character_generation.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
#include <vector>

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv) try {
    if (argc != 4) return 2;
    std::ifstream input(argv[1]), picture(argv[3], std::ios::binary);
    const auto cases = Json::parse(input);
    const std::string png{std::istreambuf_iterator<char>(picture), {}};
    if (png.empty()) throw std::runtime_error("Missing reference PNG");
    const auto& example = cases.at(argv[2]);
    const auto& config = example.at("input");
    const auto& expected = example.at("expect");
    CharacterGenerationSettings settings;
    settings.model = config.value("model", settings.model);
    settings.smart = config.value("smart", false);
    const bool walk = config.value("walk", false);
    const std::string reference = config.value("empty", false) ? "" : png;
    CharacterGenerationJob job;
    CharacterAnalysis analysis;
    std::string image, error;
    Json trace = Json::array();
    std::vector<std::string> calls;
    bool contract = true;
    std::size_t downloadIndex = 0;
    const auto start = Clock::now();
    const auto elapsed = [&] {return std::chrono::duration<double, std::milli>(Clock::now() - start).count();};
    const auto transport = [&](const CharacterHttpRequest& req, const std::atomic_bool&) {
        const std::string step = req.method == "GET" ? "D" :
            req.url.ends_with("chat/completions") ? "A" : "G";
        calls.push_back(step);
        Json event{{"step",step},{"ms",elapsed()},{"method",req.method},{"url",req.url}};
        CharacterHttpResponse response;
        if (step == "D") {
            contract &= req.bearer.empty() && req.url == "https://fixture.invalid/sprite.png";
            const auto statuses = config.value("downloads", std::vector<int>{200});
            response.status = statuses.at(std::min(downloadIndex++, statuses.size()-1));
            response.body = response.status == 200 ? png : "";
            event["response_bytes"] = response.body.size();
        } else {
            contract &= req.bearer == "fixture-only";
            const auto payload = Json::parse(req.body);
            event["model"] = payload.at("model");
            if (step == "A") {
                response.status = config.value("analysis_status", 200);
                auto fields = config.at("fields");
                response.body = Json{{"choices", {{{"message", {{"content",fields.dump()}}}}}}}.dump();
            } else {
                response.status = config.value("generation_status",200);
                const auto& prompt = payload.at("input").at("messages").at(0).at("content").at(1).at("text").get_ref<const std::string&>();
                const auto& params = payload.at("parameters");
                contract &= params.at("n")==1 && params.at("size")=="1024*1024" && params.at("watermark")==false;
                contract &= prompt.find(walk ? "four full-body frames" : "画面右边缘") != std::string::npos;
                event["prompt_chars_utf8_bytes"] = prompt.size();
                response.body = config.at("generation").dump();
            }
            event["response"] = Json::parse(response.body);
        }
        event["http"] = response.status;
        trace.push_back(std::move(event));
        return response;
    };
    try {
        job.Start(settings,"fixture-only",reference,transport,walk ? CharacterImageKind::WalkCycle : CharacterImageKind::Idle);
        while (job.Busy()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!job.Take(image,error,&analysis)) throw std::runtime_error("Missing completion");
    } catch (const std::exception& e) {error=e.what();}
    const bool imageMatches = !image.empty() && image == png;
    const auto name = expected.value("name",std::string{});
    const bool passed = contract && calls == expected.at("calls").get<std::vector<std::string>>() &&
        imageMatches == expected.at("image").get<bool>() && analysis.fallback == expected.value("fallback",false) &&
        analysis.name == name && (expected.contains("error_contains") ?
            error.find(expected.at("error_contains").get<std::string>()) != std::string::npos : error.empty());
    Json result{{"id",argv[2]},{"ms",elapsed()},{"pass",passed},{"calls",calls},{"trace",trace},
        {"image_matches",imageMatches},{"fallback",analysis.fallback},{"name",analysis.name},{"error",error},
        {"request_contract",contract},{"manual_review",nullptr}};
    std::cout << result.dump() << '\n';
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n'; return 2;
}
