#include "content_agent.h"
#include "character.h"
#include <iostream>
#include <stdexcept>

namespace {
using Json = nlohmann::json;

void Require(bool condition, const char* explanation) {
    if (!condition) throw std::runtime_error(explanation);
}

const Json readContext{{"tool", "read_creation_context"}, {"args", Json::object()}};

Json Draft(int amount = 2) {
    return {{"tool", "validate_draft"}, {"args", {{"draft", {
        {"name", "灰隼"}, {"description", "远程弩手"}, {"motion", "ranged"}, {"motion_strength", 1.1},
        {"prts", {{"wave", "检测到敌方活动。"}, {"clear", "当前区域已经清理。"}}},
        {"skills", Json::array({
            {{"name", "弩箭"}, {"description", "连射三支弩箭。"}, {"type", "projectile"},
             {"cooldown", 8}, {"amount", amount}, {"count", 3}},
            {{"name", "恢复"}, {"description", "恢复两点生命。"}, {"type", "heal"},
             {"cooldown", 12}, {"amount", 2}, {"count", 1}}
        })}
    }}}}};
}

Json LastToolResult(const Json& messages) {
    Require(messages.size() >= 4 && messages.back().at("role") == "user", "Missing tool result message");
    const auto result = Json::parse(messages.back().at("content").get<std::string>());
    Require(result.at("type") == "tool_result", "Tool result missing protocol marker");
    Require(messages.at(messages.size() - 2).at("role") == "assistant", "Model request was not preserved");
    return result.at("result");
}

struct Simulation {
    ContentAgentHooks hooks;
    unsigned requests = 0;
    unsigned approvals = 0;
    unsigned saves = 0;
    Json saved;
    std::vector<Json> log;

    Simulation(bool approve = true, bool saveFails = false) {
        hooks.askModel = [this](const Json& messages, ContentDeadline) {
            ++requests;
            if (requests == 1) return readContext;
            const auto result = LastToolResult(messages);
            if (requests == 2) {
                Require(result.at("context").contains("skill"), "Model did not receive project constraints");
                return Draft(99);
            }
            if (requests == 3) {
                Require(result.at("ok") == false && result.at("error").get<std::string>().find("amount") != std::string::npos,
                        "Invalid parameter did not reach model as an actionable error");
                return Draft();
            }
            Require(result.at("skill_trials") == 2, "Skill trials did not pass");
            return Json{{"finish", result.at("candidate_id")}};
        };
        hooks.confirm = [this, approve](const Json& preview, ContentDeadline) {
            ++approvals;
            Require(preview.at("prts").contains("wave"), "Preview missing PRTS lines");
            return approve;
        };
        hooks.save = [this, saveFails](const Json& package) {
            ++saves;
            if (saveFails) throw std::runtime_error("Disk write failed");
            saved = package;
        };
        hooks.log = [this](Json event) { log.push_back(std::move(event)); };
    }

    ContentAgentResult Run() {
        auto result = RunContentAgent("创建弩手草稿", "agent_test", hooks);
        Require(log.back().at("status") == result.status && log.back().at("step") == result.modelTurns &&
                log.back().at("task_id") == "agent_test", "Final trace missing task status or turn count");
        return result;
    }
};
}

int main() try {
    Simulation normal;
    const auto completed = normal.Run();
    Require(completed.status == "saved" && completed.modelTurns == 4 && normal.approvals == 1 && normal.saves == 1,
            "Valid correction/approval did not save once");
    const auto character = Character::FromJson(normal.saved.at("character").dump());
    Require(character.assets.motionTemplate == "ranged" && character.skills.at(0).effects.at(0).count == 3,
            "Accepted character data did not round trip");

    Simulation denied(false);
    Require(denied.Run().status == "declined" && denied.approvals == 1 && denied.saves == 0, "Declined draft was saved");

    Simulation failing(true, true);
    Require(failing.Run().status == "save_failed" && failing.saves == 1, "Save failure was retried or reported as success");

    Simulation stepLimit;
    stepLimit.hooks.askModel = [](const Json&, ContentDeadline) { return readContext; };
    const auto limited = stepLimit.Run();
    Require(limited.status == "step_limit" && limited.modelTurns == 8 && stepLimit.approvals == 0 && stepLimit.saves == 0,
            "Valid but repetitive model calls exceeded the step budget");

    Simulation unknown;
    unknown.hooks.askModel = [](const Json&, ContentDeadline) {
        return Json{{"tool", "run_shell"}, {"args", Json::object()}};
    };
    Require(unknown.Run().status == "correction_limit" && unknown.approvals == 0 && unknown.saves == 0,
            "Unknown tool bypassed the allowlist or correction limit");

    Simulation premature;
    premature.hooks.askModel = [](const Json&, ContentDeadline) { return Json{{"finish", "draft_1"}}; };
    Require(premature.Run().status == "correction_limit" && premature.approvals == 0 && premature.saves == 0,
            "Unvalidated draft reached confirmation");

    Simulation cancelled;
    cancelled.hooks.cancelled = [&] { return cancelled.approvals > 0; };
    Require(cancelled.Run().status == "cancelled" && cancelled.saves == 0, "Cancellation after review did not block saving");

    Simulation modelError;
    modelError.hooks.askModel = [](const Json&, ContentDeadline) -> Json { throw std::runtime_error("HTTP error"); };
    Require(modelError.Run().status == "model_error" && modelError.approvals == 0 && modelError.saves == 0,
            "Provider failure was reported as a successful draft");

    for (const auto& [field, status] : {std::pair{"clarify", "needs_information"},
                                       std::pair{"unsupported", "unsupported"}}) {
        Simulation terminal;
        terminal.hooks.askModel = [field](const Json&, ContentDeadline) { return Json{{field, "请调整角色需求。"}}; };
        Require(terminal.Run().status == status && terminal.approvals == 0 && terminal.saves == 0,
                "Terminal feedback saved an unwanted draft");
    }

    Simulation invalidFeedback;
    invalidFeedback.hooks.askModel = [](const Json&, ContentDeadline) {
        return Json{{"clarify", "请说明定位。"}, {"finish", "draft_1"}};
    };
    Require(invalidFeedback.Run().status == "correction_limit" && invalidFeedback.saves == 0,
            "Ambiguous feedback bypassed the action schema");

    std::cout << "Content agent tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
