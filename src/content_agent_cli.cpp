#include "content_agent.h"
#include "character_generation.h"
#include "file_path.h"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define DrawText Win32DrawText
#define CloseWindow Win32CloseWindow
#define ShowCursor Win32ShowCursor
#define Rectangle Win32Rectangle
#include <windows.h>
#include <conio.h>
#undef DrawText
#undef CloseWindow
#undef ShowCursor
#undef Rectangle
#endif

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
std::atomic_bool interrupted{false};

#ifdef _WIN32
BOOL WINAPI Interrupt(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    interrupted.store(true);
    return TRUE;
}
#endif

std::string Utf8(const fs::path& path) {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

// Limit what can be copied from server error envelopes into logs or the terminal.
std::string DiagnosticField(const Json& data, const char* key) {
    if (!data.is_object() || !data.contains(key) || !data.at(key).is_string()) return {};
    auto value = data.at(key).get<std::string>();
    if (value.size() > 100 || value.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._") != std::string::npos) return {};
    return value;
}

CharacterHttpResponse WaitForModel(CharacterHttpRequest request, ContentDeadline deadline) {
    // WinHTTP may still be waiting for a server that accepted the request. The
    // worker owns its data, and a late result can never enter the agent loop.
    auto cancel = std::make_shared<std::atomic_bool>(false);
    std::promise<CharacterHttpResponse> promise;
    auto future = promise.get_future();
    std::thread([request = std::move(request), cancel, promise = std::move(promise)]() mutable {
        try {
            promise.set_value(SendCharacterHttp(request, *cancel));
        } catch (...) {
            promise.set_exception(std::current_exception());
        }
    }).detach();
    while (!interrupted.load() && Clock::now() < deadline) {
        const auto waitUntil = std::min(deadline, Clock::now() + 50ms);
        if (future.wait_until(waitUntil) == std::future_status::ready) return future.get();
    }
    cancel->store(true);
    throw std::runtime_error(interrupted.load() ? "Cancelled" : "Model request timed out");
}

Json AskBailian(const CharacterGenerationSettings& settings, const std::string& key,
                const Json& messages, ContentDeadline deadline, const std::function<void(Json)>& log,
                const ContentAgentConfig& config) {
    const Json body{{"model", settings.analysisModel}, {"messages", messages},
                    {"max_tokens", config.maxTokens}, {"enable_thinking", false},
                    {"response_format", {{"type", "json_object"}}}};
    const auto start = Clock::now();
    CharacterHttpResponse response;
    try {
        response = WaitForModel({settings.apiHost + "/compatible-mode/v1/chat/completions", "POST", key,
                                 body.dump(), 256 * 1024}, deadline);
    } catch (const std::exception& error) {
        log({{"event", "model_transport_error"}, {"model", settings.analysisModel}, {"error", error.what()}});
        std::cerr << error.what() << '\n';
        throw;
    }
    const auto envelope = Json::parse(response.body, nullptr, false);
    const auto& error = envelope.is_object() && envelope.contains("error") ? envelope.at("error") : envelope;
    auto code = DiagnosticField(error, "code");
    if (code.empty()) code = DiagnosticField(error, "type");
    const auto requestId = DiagnosticField(envelope, "request_id");
    log({{"event", "model_response"}, {"model", settings.analysisModel}, {"http_status", response.status},
         {"error_code", code}, {"request_id", requestId}, {"completion_id", DiagnosticField(envelope, "id")},
         {"usage", envelope.is_object() ? envelope.value("usage", Json::object()) : Json::object()},
         {"duration_ms", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count()}});
    if (response.status != 200) {
        std::cerr << "Bailian HTTP " << response.status << ' ' << code;
        if (!requestId.empty()) std::cerr << " (request " << requestId << ')';
        std::cerr << '\n';
        throw std::runtime_error("Bailian model request failed");
    }
    // Invalid assistant content is fed back as a protocol error by the harness.
    try {
        auto action = Json::parse(envelope.at("choices").at(0).at("message").at("content").get<std::string>(), nullptr, false);
        if (!action.is_discarded()) return action;
    } catch (const Json::exception&) {}
    return nullptr;
}

void WriteJson(const fs::path& path, const Json& value) {
    std::ofstream file(path, std::ios::binary);
    file << value.dump(2) << '\n';
    file.close();
    if (!file) throw std::runtime_error("Could not write the draft file");
}

void SaveDraft(const Json& package, const fs::path& destination, const fs::path& sprite) {
    auto staging = destination;
    staging += ".pending";
    if (!fs::create_directory(staging)) throw std::runtime_error("Draft staging directory already exists");
    fs::copy_file(sprite, staging / "sprite.png");
    WriteJson(staging / "character.json", package.at("character"));
    WriteJson(staging / "prts.json", {{"schemaVersion", 1}, {"lines", package.at("prts")}});
    // Only a complete directory receives the final name. An I/O failure leaves
    // the .pending directory available for inspection.
    fs::rename(staging, destination);
    std::ifstream saved(destination / "character.json", std::ios::binary);
    const auto reread = Json::parse(saved);
    if (reread != package.at("character")) throw std::runtime_error("Saved character differs from validated draft");
}

bool Confirm(const Json& package, const fs::path& destination, ContentDeadline deadline) {
    const auto& character = package.at("character");
    std::cout << "\n角色草稿 " << character.at("name").get<std::string>() << '\n'
              << character.at("description").get<std::string>() << '\n'
              << "动作模板 " << character.at("assets").at("motionTemplate").get<std::string>()
              << "，动作幅度 " << character.at("assets").at("motionStrength") << '\n'
              << "PRTS 交战 " << package.at("prts").at("wave").get<std::string>() << '\n'
              << "PRTS 清场 " << package.at("prts").at("clear").get<std::string>() << '\n';
    for (const auto& skill : character.at("skills")) {
        const auto& effect = skill.at("effects").at(0);
        std::cout << skill.at("name").get<std::string>() << " · " << skill.at("description").get<std::string>()
                  << " [" << effect.at("type").get<std::string>() << ", " << effect.at("amount") << " x "
                  << effect.at("count") << ", CD " << skill.at("cooldown") << "s]\n";
    }
#ifdef _WIN32
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    const bool console = GetConsoleMode(input, &mode);
    if (console) FlushConsoleInputBuffer(input);
    std::cout << "保存到 " << Utf8(destination) << '\n'
              << "按 Y 保存草稿，按 N 放弃（最多等待 45 秒）。\n" << std::flush;
    std::string reply;
    while (!interrupted.load() && Clock::now() < deadline) {
        if (console && _kbhit()) {
            const auto key = _getwch();
            if (key == 0 || key == 0xe0) {
                (void)_getwch(); // Discard the scan code of an extended key.
                continue;
            }
            if (key == L'y' || key == L'Y') return true;
            if (key == L'n' || key == L'N' || key == 27) return false;
        } else if (!console) {
            DWORD available = 0;
            if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) return false;
            if (available) {
                char key = 0;
                DWORD read = 0;
                if (!ReadFile(input, &key, 1, &read, nullptr) || !read) return false;
                if (key == '\n') return reply == "Y" || reply == "y" || reply == "Y\r" || reply == "y\r";
                if (reply.size() == 2) return false;
                reply += key;
                continue;
            }
        }
        std::this_thread::sleep_for(25ms);
    }
#endif
    return false;
}

int Run(int argc, const fs::path& goal, const fs::path& model) {
    if (argc < 2 || argc > 3) {
        std::cerr << "Usage: content_agent <goal> [chat-model]\n";
        return 2;
    }
    const auto app = Utf8Path(GetApplicationDirectory());
    const auto root = app / "save" / "content-agent";
    const auto key = LoadCharacterApiKey(app / "save" / "character_api.local.json");
    if (key.empty()) throw std::runtime_error("Missing API key. Set DASHSCOPE_API_KEY or configure save/character_api.local.json next to the executable.");
    auto settings = CharacterGenerationSettings::Load(app / "save" / "character_generation.json");
    const auto config = ContentAgentConfig::Load(app / "content_agent.json");
    settings.analysisModel = config.model;
    if (!model.empty()) settings.analysisModel = Utf8(model);
    settings.Validate();
    const auto sprite = app / "agent_sample_sprite.png";
    if (!fs::is_regular_file(sprite)) throw std::runtime_error("Rebuild content_agent to copy the sample sprite");

    const auto now = std::chrono::system_clock::now();
    const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const auto taskId = "agent_" + std::to_string(timestamp) + "_" + std::to_string(Clock::now().time_since_epoch().count());
    const auto destination = root / "drafts" / taskId;
    fs::create_directories(destination.parent_path());
    const auto logFile = root / (taskId + ".jsonl");
    std::ofstream stream(logFile, std::ios::binary);
    if (!stream) throw std::runtime_error("Could not open the task log");
    unsigned currentStep = 0;
    const auto log = [&](Json event) {
        event["task_id"] = taskId;
        if (event.contains("step")) currentStep = event.at("step").get<unsigned>();
        else event["step"] = currentStep;
        event["unix_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        stream << event.dump() << std::endl;
    };
    std::cout << "任务日志 " << Utf8(logFile) << '\n' << std::flush;
    const auto result = RunContentAgent(Utf8(goal), taskId, {
        [&](const Json& messages, ContentDeadline deadline) {
            return AskBailian(settings, key, messages, deadline, log, config);
        },
        [&](const Json& package, ContentDeadline deadline) { return Confirm(package, destination, deadline); },
        [&](const Json& package) { SaveDraft(package, destination, sprite); },
        [&](Json event) {
            if (event.at("event") == "model_request")
                std::cout << "正在请求模型，第 " << event.at("step") << " 轮\n" << std::flush;
            if (event.at("event") == "tool" && event.at("result").contains("message"))
                std::cout << event.at("result").at("message").get<std::string>() << '\n';
            log(std::move(event));
        },
        [] { return interrupted.load(); }
    }, config);
    std::cout << "任务状态 " << result.status << "，模型轮次 " << result.modelTurns << '\n';
    if (result.status != "saved") return 1;
    std::cout << "已保存 " << Utf8(destination) << '\n';
    return 0;
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(Interrupt, TRUE);
#else
int main(int argc, char** argv) {
#endif
    try {
        return Run(argc, argc > 1 ? fs::path(argv[1]) : fs::path{}, argc > 2 ? fs::path(argv[2]) : fs::path{});
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
