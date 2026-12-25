#include "content_agent.h"
#include "character_generation.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Keep the model contract narrow. Tools only receive data, never paths or code.
constexpr auto kContext = R"({
    "goal":"Build one character draft with two PRTS lines and two E/Q skills.",
    "motion":"Choose melee, ranged or caster; motion_strength is 0.5..1.5.",
    "prts":"Write one short combat-start line (wave) and one normal-clear line (clear). Do not invent battle facts or reveal hidden routes.",
    "skill":"Use a single instant effect per skill: projectile, melee, rain or heal. Cooldown 6..30s, amount integer 1..3, count integer 1..5, amount * count <= 10. Heal and melee must have count 1. Describe only implemented effects."
})";

void Check(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

void Fields(const Json& value, std::initializer_list<std::string_view> keys, const char* error) {
    Check(value.is_object() && value.size() == keys.size(), error);
    for (const auto key : keys) Check(value.contains(key), error);
}

std::string ShortText(const Json& value, std::size_t maxBytes, const char* error) {
    Check(value.is_string(), error);
    auto result = value.get<std::string>();
    Check(!result.empty() && result.size() <= maxBytes &&
          std::none_of(result.begin(), result.end(), [](unsigned char c) { return c < 32 || c == 127; }) &&
          result.find_first_not_of(' ') != std::string::npos, error);
    return result;
}

int Integer(const Json& value, int low, int high, const char* error) {
    Check(value.is_number_integer(), error);
    const double number = value.get<double>();
    Check(number >= low && number <= high, error);
    return value.get<int>();
}

float Number(const Json& value, float low, float high, const char* error) {
    Check(value.is_number(), error);
    const auto number = value.get<double>();
    Check(std::isfinite(number) && number >= low && number <= high, error);
    return static_cast<float>(number);
}

CharacterSkill ReadSkill(const Json& data, DamageType damage) {
    Fields(data, {"name", "description", "type", "cooldown", "amount", "count"}, "Invalid skill fields");
    CharacterSkill skill;
    skill.name = ShortText(data.at("name"), 60, "Skill name must have 1..60 UTF-8 bytes");
    skill.description = ShortText(data.at("description"), 180, "Skill description must have 1..180 UTF-8 bytes");
    skill.cooldown = Number(data.at("cooldown"), 6, 30, "Skill cooldown must be 6..30");
    SkillEffect effect;
    const auto type = ShortText(data.at("type"), 16, "Invalid skill effect type");
    if (type == "projectile") effect.type = EffectType::Projectile;
    else if (type == "melee") effect.type = EffectType::Melee;
    else if (type == "rain") effect.type = EffectType::Rain;
    else if (type == "heal") effect.type = EffectType::Heal;
    else throw std::runtime_error("Supported skill effects: projectile, melee, rain, heal");
    const auto amount = Integer(data.at("amount"), 1, 3, "Skill amount must be an integer in 1..3");
    effect.count = Integer(data.at("count"), 1, 5, "Skill count must be an integer in 1..5");
    Check(amount * effect.count <= 10, "Skill amount * count must be <= 10");
    Check((effect.type != EffectType::Heal && effect.type != EffectType::Melee) || effect.count == 1,
          "Heal and melee must use count 1");
    effect.amount = static_cast<float>(amount);
    effect.damageType = damage;
    effect.spread = 0.16F;
    if (effect.type == EffectType::Melee) effect.lifetime = 0.15F;
    skill.effects.push_back(effect);
    return skill;
}

void TrialSkills(const Character& character) {
    for (std::size_t slot = 0; slot < character.skills.size(); ++slot) {
        CharacterRuntime runtime(character);
        std::array<bool, 2> buttons{};
        buttons[slot] = true;
        int health = 1;
        std::vector<Bullet> bullets;
        runtime.Update(0, {300, 500}, 1, {400, 500}, false, buttons, health, bullets);
        const auto& effect = character.skills[slot].effects.front();
        if (effect.type == EffectType::Heal)
            Check(health == 1 + static_cast<int>(effect.amount) && bullets.empty(), "Heal trial failed");
        else
            Check(bullets.size() == static_cast<std::size_t>(effect.count), "Skill spawn trial failed");
        Check(runtime.PerformedAction() && runtime.Skills()[slot].cooldown > 0, "Skill activation trial failed");
    }
}

Json ValidateDraft(const Json& draft, const std::string& id) {
    Fields(draft, {"name", "description", "motion", "motion_strength", "prts", "skills"}, "Invalid draft fields");
    const auto motion = ShortText(draft.at("motion"), 12, "Invalid motion template");
    Check(motion == "melee" || motion == "ranged" || motion == "caster", "Motion must be melee, ranged or caster");
    auto character = MakeGeneratedCharacter(id, ShortText(draft.at("name"), 60, "Invalid character name"),
                                           motion == "melee" ? 0 : (motion == "ranged" ? 1 : 2));
    character.description = ShortText(draft.at("description"), 360, "Invalid character description");
    character.assets.motionStrength = Number(draft.at("motion_strength"), 0.5F, 1.5F, "Motion strength must be 0.5..1.5");
    character.assets.sprite = "sprite.png";
    const auto& skills = draft.at("skills");
    Check(skills.is_array() && skills.size() == 2, "Exactly two skills are required");
    character.skills.clear();
    for (const auto& skill : skills) character.skills.push_back(ReadSkill(skill, character.attack.damageType));
    const auto& lines = draft.at("prts");
    Fields(lines, {"wave", "clear"}, "PRTS requires wave and clear fields");
    const auto wave = ShortText(lines.at("wave"), 180, "Invalid PRTS wave line");
    const auto clear = ShortText(lines.at("clear"), 180, "Invalid PRTS clear line");
    Check(wave != clear, "PRTS wave and clear lines must be distinct");
    character.Validate();
    TrialSkills(character);
    return {{"schemaVersion", 1}, {"task_id", id}, {"character", Json::parse(character.ToJson())},
            {"prts", {{"wave", wave}, {"clear", clear}}}};
}

void Append(Json& messages, const char* role, const Json& content) {
    messages.push_back({{"role", role}, {"content", content.dump()}});
}
}

ContentAgentResult RunContentAgent(const std::string& goal, const std::string& taskId,
                                  const ContentAgentHooks& hooks, const ContentAgentConfig& config) {
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::seconds(config.taskSeconds);
    unsigned turns = 0;
    const auto log = [&](Json event) {
        event["task_id"] = taskId;
        event["step"] = turns;
        event["elapsed_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        hooks.log(std::move(event));
    };
    const auto stop = [&](const std::string& status) {
        log({{"event", "finished"}, {"status", status}});
        return ContentAgentResult{status, turns};
    };
    const auto cancelled = [&] { return hooks.cancelled && hooks.cancelled(); };
    log({{"event", "start"}, {"goal_bytes", goal.size()}, {"max_turns", config.maxTurns}});
    if (goal.empty() || goal.size() > 1200) return stop("invalid_goal");

    Json messages = Json::array({{{"role", "system"}, {"content", config.systemPrompt}}});
    Append(messages, "user", {{"goal", goal}});

    bool contextRead = false;
    unsigned errors = 0;
    std::string candidateId;
    Json package;
    while (turns < static_cast<unsigned>(config.maxTurns)) {
        if (cancelled()) return stop("cancelled");
        if (Clock::now() >= deadline) return stop("timed_out");
        const auto modelDeadline = std::min(deadline, Clock::now() + std::chrono::seconds(config.modelSeconds));
        ++turns;
        log({{"event", "model_request"}});
        Json action;
        try {
            action = hooks.askModel(messages, modelDeadline);
        } catch (...) {
            if (cancelled()) return stop("cancelled");
            if (Clock::now() >= modelDeadline) return stop("timed_out");
            return stop("model_error");
        }
        if (cancelled()) return stop("cancelled");
        if (Clock::now() >= modelDeadline) return stop("timed_out");

        const auto toolStart = Clock::now();
        const auto toolDeadline = std::min(deadline, toolStart + std::chrono::seconds(config.toolSeconds));
        std::string tool = "invalid";
        Json result;
        bool accepted = false;
        bool finish = false;
        std::string terminalStatus;
        try {
            if (action.is_object() && (action.contains("clarify") || action.contains("unsupported"))) {
                const auto field = action.contains("clarify") ? "clarify" : "unsupported";
                Fields(action, {field}, "Expected one terminal feedback field");
                const auto reason = ShortText(action.at(field), 600, "Feedback must have 1..600 UTF-8 bytes");
                tool = field;
                terminalStatus = action.contains("clarify") ? "needs_information" : "unsupported";
                result = {{"ok", true}, {"message", reason}};
            } else if (action.is_object() && action.contains("finish")) {
                tool = "finish";
                Fields(action, {"finish"}, "Invalid finish fields");
                Check(!candidateId.empty() && action.at("finish") == candidateId, "Finish requires latest validated candidate_id");
                finish = true;
                result = {{"ok", true}, {"candidate_id", candidateId}};
            } else {
                Fields(action, {"tool", "args"}, "Expected tool and args fields");
                const auto name = ShortText(action.at("tool"), 32, "Invalid tool name");
                const auto& args = action.at("args");
                if (name == "read_creation_context") {
                    tool = name;
                    Fields(args, {}, "read_creation_context args must be empty");
                    result = {{"ok", true}, {"context", Json::parse(kContext)}};
                    contextRead = true;
                } else if (name == "validate_draft") {
                    tool = name;
                    candidateId.clear();
                    Check(contextRead, "Read creation context before validation");
                    Fields(args, {"draft"}, "validate_draft requires draft");
                    package = ValidateDraft(args.at("draft"), taskId);
                    candidateId = "draft_" + std::to_string(turns);
                    result = {{"ok", true}, {"candidate_id", candidateId}, {"skill_trials", 2}, {"prts_lines", 2}};
                } else {
                    throw std::runtime_error("Unknown tool; use read_creation_context or validate_draft");
                }
            }
            accepted = true;
        } catch (const std::exception& error) {
            result = {{"ok", false}, {"error", error.what()}};
            ++errors;
        }
        log({{"event", "tool"}, {"tool", tool}, {"argument_bytes", action.dump().size()},
             {"result", result}, {"error_type", accepted ? "none" : "tool_rejected"},
             {"duration_ms", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - toolStart).count()}});
        if (cancelled()) return stop("cancelled");
        if (Clock::now() >= toolDeadline) return stop("timed_out");
        if (errors > static_cast<unsigned>(config.maxCorrections)) return stop("correction_limit");
        if (!terminalStatus.empty()) return stop(terminalStatus);
        if (!finish) {
            Append(messages, "assistant", action);
            Append(messages, "user", {{"type", "tool_result"}, {"call_id", turns}, {"tool", tool}, {"result", result}});
            continue;
        }

        const auto reviewDeadline = std::min(deadline, Clock::now() + std::chrono::seconds(config.reviewSeconds));
        log({{"event", "waiting_confirmation"}, {"candidate_id", candidateId}});
        const bool confirmed = hooks.confirm(package, reviewDeadline);
        if (cancelled()) return stop("cancelled");
        if (Clock::now() >= reviewDeadline) return stop("confirmation_timeout");
        if (!confirmed) return stop("declined");
        log({{"event", "confirmed"}, {"candidate_id", candidateId}});
        try {
            hooks.save(package);
        } catch (...) {
            return stop("save_failed");
        }
        return stop("saved");
    }
    return stop("step_limit");
}
