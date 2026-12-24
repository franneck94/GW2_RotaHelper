#ifdef GW2ROTA_WITH_GW2_RE

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "imgui.h"
#include "nlohmann/json.hpp"
#include "rtapi/RTAPI.hpp"

#include "gw2re/game/SkillCastTracker.h"

#include "CombatLogCastTracker.h"
#include "MumbleUtils.h"
#include "RenderUtils.h"
#include "RtapiEvents.h"
#include "Settings.h"
#include "Shared.h"
#include "SkillCasts.h"

namespace
{
constexpr auto CANCELLED_SKILLS_TIME = std::chrono::seconds(60);
constexpr auto TABLE_FLAGS = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
constexpr auto TABLE_HEIGHT = 220.0f;

const auto SUCCESS_COLOR = ImVec4(0.5f, 0.9f, 0.5f, 1.0f);
const auto CANCELLED_COLOR = ImVec4(1.0f, 0.4f, 0.4f, 1.0f);
const auto RUNNING_COLOR = ImVec4(1.0f, 0.85f, 0.4f, 1.0f);
const auto WARNING_COLOR = ImVec4(1.0f, 0.55f, 0.35f, 1.0f);

SkillCastTracker memory_tracker;
CombatLogCastTracker rtapi_tracker;
bool is_tracking = false;

/* Counts what RTAPI sends, to see why casts are missing. The events come from another thread. */
struct EventCounter
{
    const char *label;
    std::atomic<std::uint32_t> total = 0;
    std::atomic<std::uint32_t> own = 0;
    std::atomic<std::uint32_t> invalid = 0;
};

EventCounter agent_events{"Agents (own: your character)"};
EventCounter begin_events{"Skill begin"};
EventCounter end_events{"Skill end"};
EventCounter interrupt_events{"Interrupt (own: you were interrupted)"};
EventCounter health_events{"Damage and healing"};
EventCounter avoided_events{"Blocked, evaded, missed or absorbed"};
const auto EVENT_COUNTERS =
    std::array{&agent_events, &begin_events, &end_events, &interrupt_events, &health_events, &avoided_events};

template <typename Payload>
const Payload *read_payload(EventCounter &counter, const void *arguments)
{
    const auto *payload = static_cast<const Payload *>(arguments);
    if (payload == nullptr || payload->Size < sizeof(Payload))
    {
        ++counter.invalid;
        return nullptr;
    }
    ++counter.total;
    return payload;
}

void count_own(EventCounter &counter, const std::uint32_t agent_id)
{
    if (rtapi_tracker.IsOwnCharacter(agent_id))
        ++counter.own;
}

void on_agent_known(void *arguments)
{
    const auto *agent = read_payload<RTAPI::CombatAgent>(agent_events, arguments);
    if (agent == nullptr)
        return;

    if (agent->IsSelf != 0)
        ++agent_events.own;
    rtapi_tracker.AgentKnown(agent->ID, agent->IsSelf != 0);
}

void on_agent_removed(void *arguments)
{
    if (const auto *agent = static_cast<const RTAPI::CombatAgent *>(arguments);
        agent != nullptr && agent->Size >= sizeof(*agent))
        rtapi_tracker.AgentRemoved(agent->ID);
}

/* One callback per event, so nothing depends on the numbers of ECombatEventType in the installed RTAPI version. */
void on_skill_begin(void *arguments)
{
    if (const auto *event = read_payload<RTAPI::CombatEvent>(begin_events, arguments))
    {
        count_own(begin_events, event->SourceID);
        rtapi_tracker.SkillBegin(event->SourceID, event->SkillID, event->Time);
    }
}

void on_skill_end(void *arguments)
{
    if (const auto *event = read_payload<RTAPI::CombatEvent>(end_events, arguments))
    {
        count_own(end_events, event->SourceID);
        rtapi_tracker.SkillEnd(event->SourceID, event->SkillID, event->Time);
    }
}

void on_interrupt(void *arguments)
{
    if (const auto *event = read_payload<RTAPI::CombatEvent>(interrupt_events, arguments))
    {
        count_own(interrupt_events, event->DestinationID);
        rtapi_tracker.Interrupted(event->DestinationID, event->Time);
    }
}

void on_health(void *arguments)
{
    if (const auto *event = read_payload<RTAPI::CombatEvent>(health_events, arguments))
    {
        count_own(health_events, event->SourceID);
        /* conditions tick long after the cast */
        if (event->IsConditionDamage == 0)
            rtapi_tracker.SkillHit(event->SourceID, event->SkillID, event->Time);
    }
}

/* The skill was used, even though it did nothing. */
void on_avoided(void *arguments)
{
    if (const auto *event = read_payload<RTAPI::CombatEvent>(avoided_events, arguments))
    {
        count_own(avoided_events, event->SourceID);
        rtapi_tracker.SkillHit(event->SourceID, event->SkillID, event->Time);
    }
}

struct EventSubscription
{
    const char *name;
    EVENT_CONSUME callback;
};

constexpr auto SUBSCRIPTIONS = std::array{
    EventSubscription{EV_RTAPI_COMBAT_AGENT_ADDED, on_agent_known},
    EventSubscription{EV_RTAPI_COMBAT_AGENT_UPDATED, on_agent_known},
    EventSubscription{EV_RTAPI_COMBAT_AGENT_REMOVED, on_agent_removed},
    EventSubscription{EV_RTAPI_COMBAT_SKILL_BEGIN, on_skill_begin},
    EventSubscription{EV_RTAPI_COMBAT_SKILL_END, on_skill_end},
    EventSubscription{EV_RTAPI_COMBAT_INTERRUPT, on_interrupt},
    EventSubscription{EV_RTAPI_COMBAT_HEALTH, on_health},
    EventSubscription{EV_RTAPI_COMBAT_BLOCK, on_avoided},
    EventSubscription{EV_RTAPI_COMBAT_EVADE, on_avoided},
    EventSubscription{EV_RTAPI_COMBAT_MISSED_BY_SOURCE, on_avoided},
    EventSubscription{EV_RTAPI_COMBAT_MISSED_TARGET, on_avoided},
    EventSubscription{EV_RTAPI_COMBAT_INVULNERABILITY_ABSORB, on_avoided},
    EventSubscription{EV_RTAPI_COMBAT_SKILL_ABSORBED, on_avoided},
};

std::map<std::uint32_t, std::string> load_skill_names()
{
    std::map<std::uint32_t, std::string> names;
    try
    {
        std::ifstream file(Globals::RenderData.data_path / "skills" / "gw2_skills_en.json");
        for (const auto &skill : nlohmann::json::parse(file))
        {
            if (const auto id = skill.value("id", 0); id > 0)
                names[static_cast<std::uint32_t>(id)] = skill.value("name", std::string{});
        }
    }
    catch (const std::exception &)
    {
        /* the skill IDs are shown instead of the names then */
    }
    return names;
}

std::string skill_name(const std::uint32_t skill_id)
{
    static const auto names = load_skill_names();
    const auto name = names.find(skill_id);
    return name != names.end() ? name->second : "Skill " + std::to_string(skill_id);
}

std::string slot_name(const std::uint32_t slot)
{
    constexpr auto names = std::array{"Heal",
                                      "Utility 1",
                                      "Utility 2",
                                      "Utility 3",
                                      "Elite",
                                      "Weapon 1",
                                      "Weapon 2",
                                      "Weapon 3",
                                      "Weapon 4",
                                      "Weapon 5"};
    if (slot < names.size())
        return names[slot];
    return slot == SkillCastTracker::NO_SLOT ? "-" : "Slot " + std::to_string(slot);
}

const char *result_name(const SkillCastResult result)
{
    switch (result)
    {
    case SkillCastResult::Completed:
        return "Success (completed)";
    case SkillCastResult::Fired:
        return "Success (fired)";
    case SkillCastResult::Cancelled:
        return "Cancelled";
    case SkillCastResult::Running:
    default:
        return "Casting";
    }
}

const char *result_name(const CombatLogCastResult result)
{
    switch (result)
    {
    case CombatLogCastResult::Ended:
        return "Ended";
    case CombatLogCastResult::Interrupted:
        return "Interrupted";
    case CombatLogCastResult::NoEnd:
        return "No end event";
    case CombatLogCastResult::NoBegin:
        return "No begin event";
    case CombatLogCastResult::Hit:
        return "Hit";
    case CombatLogCastResult::Running:
    default:
        return "Casting";
    }
}

ImVec4 result_color(const SkillCastResult result)
{
    if (result == SkillCastResult::Running)
        return RUNNING_COLOR;
    return result == SkillCastResult::Cancelled ? CANCELLED_COLOR : SUCCESS_COLOR;
}

std::string milliseconds(const std::chrono::milliseconds time)
{
    return std::format("{} ms", time.count());
}

std::string cast_time(const SkillCast &cast)
{
    if (cast.cast_time.has_value())
        return milliseconds(*cast.cast_time);
    return cast.result == SkillCastResult::Running ? milliseconds(cast.duration) : "unknown";
}

void copy_casts(const std::vector<SkillCast> &casts)
{
    auto text = std::string{"Skill ID\tSkill\tSlot\tCast Time\tDuration\tResult\tStatus\tProgress\tTakes Effect After\n"};
    for (const auto &cast : casts)
    {
        text += std::format("{}\t{}\t{}\t{}\t{}\t{}\t0x{:X}\t{}\t{}\n",
                            cast.skill_id,
                            skill_name(cast.skill_id),
                            slot_name(cast.slot),
                            cast_time(cast),
                            milliseconds(cast.duration),
                            result_name(cast.result),
                            cast.status,
                            milliseconds(cast.progress),
                            cast.effect_time.has_value() ? milliseconds(*cast.effect_time) : "unknown");
    }
    ImGui::SetClipboardText(text.c_str());
}

void render_tracker_state()
{
    if (!is_tracking)
        return;

    switch (memory_tracker.CurrentState())
    {
    case SkillCastTracker::State::UnknownGameVersion:
        ImGui::TextColored(WARNING_COLOR, "The game was probably updated, the skill casts cannot be read anymore.");
        break;
    case SkillCastTracker::State::Searching:
        ImGui::TextColored(WARNING_COLOR, "Game data not found. If it stays like this on a map, the game was updated.");
        break;
    case SkillCastTracker::State::WaitingForCharacter:
        ImGui::TextUnformatted("Waiting for your character...");
        break;
    case SkillCastTracker::State::Tracking:
    default:
        break;
    }
}

void render_casts()
{
    const auto casts = memory_tracker.Casts();
    if (ImGui::Button("Copy list"))
        copy_casts(casts);
    ImGui::SameLine();
    if (ImGui::Button("Clear list"))
    {
        memory_tracker.Clear();
        rtapi_tracker.Clear();
    }

    render_tracker_state();

    if (casts.empty() || !ImGui::BeginTable("SkillCasts", 7, TABLE_FLAGS, ImVec2(0.0f, TABLE_HEIGHT)))
        return;

    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Skill ID", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Cast time", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("With aftercast", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Result", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();

    for (const auto &cast : casts)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%u", cast.skill_id);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(skill_name(cast.skill_id).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(slot_name(cast.slot).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(cast_time(cast).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(milliseconds(cast.duration).c_str());
        ImGui::TableNextColumn();
        ImGui::TextColored(result_color(cast.result), "%s", result_name(cast.result));
        ImGui::TableNextColumn();
        ImGui::Text("0x%X", cast.status);
    }
    ImGui::EndTable();
}

constexpr auto COMPARISON_COLUMNS =
    std::array{"Skill ID", "Skill", "Memory", "Memory cast time", "RTAPI", "RTAPI time", "Start difference"};

std::array<std::string, COMPARISON_COLUMNS.size()> comparison_cells(const CastComparison &row)
{
    const auto &[memory, combat_log] = row;
    const auto skill_id = memory.has_value() ? memory->skill_id : combat_log->skill_id;
    const auto has_duration = combat_log.has_value() && combat_log->result != CombatLogCastResult::NoEnd &&
                              combat_log->result != CombatLogCastResult::NoBegin &&
                              combat_log->result != CombatLogCastResult::Hit;
    auto start_difference = std::string{"-"};
    if (memory.has_value() && combat_log.has_value())
    {
        const auto difference =
            std::chrono::duration_cast<std::chrono::milliseconds>(memory->start - combat_log->start);
        start_difference = combat_log->result == CombatLogCastResult::Hit ? "Hit after " + milliseconds(-difference)
                                                                          : milliseconds(difference);
    }
    return {
        std::to_string(skill_id),
        skill_name(skill_id),
        memory.has_value() ? result_name(memory->result) : "Missing",
        memory.has_value() ? cast_time(*memory) : "-",
        combat_log.has_value() ? result_name(combat_log->result) : "Missing",
        has_duration ? milliseconds(combat_log->duration) : "-",
        start_difference,
    };
}

template <typename Cells>
std::string tab_separated(const Cells &cells)
{
    auto line = std::string{};
    for (const auto &cell : cells)
        line += (line.empty() ? "" : "\t") + std::string{cell};
    return line + '\n';
}

void copy_comparison(const std::vector<CastComparison> &rows)
{
    auto text = tab_separated(COMPARISON_COLUMNS);
    for (const auto &row : rows)
        text += tab_separated(comparison_cells(row));

    text += "\nRTAPI event\tReceived\tOwn\tInvalid\n";
    for (const auto *counter : EVENT_COUNTERS)
        text += std::format("{}\t{}\t{}\t{}\n",
                            counter->label,
                            counter->total.load(),
                            counter->own.load(),
                            counter->invalid.load());
    ImGui::SetClipboardText(text.c_str());
}

void render_event_counters()
{
    constexpr auto flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg;
    if (!ImGui::BeginTable("RTAPIEvents", 4, flags))
        return;

    ImGui::TableSetupColumn("RTAPI event", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Received", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Own", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Invalid", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (const auto *counter : EVENT_COUNTERS)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(counter->label);
        for (const auto *value : {&counter->total, &counter->own, &counter->invalid})
        {
            ImGui::TableNextColumn();
            ImGui::Text("%u", value->load());
        }
    }
    ImGui::EndTable();
}

void render_comparison()
{
    const auto rows = CompareCasts(memory_tracker.Casts(), rtapi_tracker.Casts());
    if (ImGui::Button("Copy comparison"))
        copy_comparison(rows);
    SetTooltip(std::vector{
        std::string{"Compares our memory reading with the combat events of the RTAPI addon."},
        std::string{"RTAPI only says that a cast ended, not whether it was cancelled, and it sends nothing in PvP."},
        std::string{"Without begin and end events, a cast is detected by its hits. Skills that hit nothing are missing."},
        std::string{"Skills that keep hitting, like fields on the ground, can show up more than once."},
    });

    if (!RtapiEv::IsLoaded())
        ImGui::TextColored(WARNING_COLOR, "The RTAPI addon is not loaded.");
    else if (!rtapi_tracker.KnowsOwnCharacter())
        ImGui::TextColored(RUNNING_COLOR,
                           "RTAPI has not announced your character yet. Fight something or change the map.");
    else if (begin_events.own == 0 && health_events.own > 0)
        ImGui::TextColored(RUNNING_COLOR, "RTAPI sends no skill casts of your character, using your hits instead.");

    render_event_counters();

    if (rows.empty() || !ImGui::BeginTable("SkillCastComparison",
                                           static_cast<int>(COMPARISON_COLUMNS.size()),
                                           TABLE_FLAGS,
                                           ImVec2(0.0f, TABLE_HEIGHT)))
        return;

    ImGui::TableSetupScrollFreeze(0, 1);
    for (const auto *column : COMPARISON_COLUMNS)
        ImGui::TableSetupColumn(column,
                                column == COMPARISON_COLUMNS[1] ? ImGuiTableColumnFlags_WidthStretch
                                                                : ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();

    for (const auto &row : rows)
    {
        const auto is_running = (row.memory.has_value() && row.memory->result == SkillCastResult::Running) ||
                                (row.combat_log.has_value() && row.combat_log->result == CombatLogCastResult::Running);
        const auto is_missing = !is_running && (!row.memory.has_value() || !row.combat_log.has_value());
        ImGui::TableNextRow();
        for (const auto &cell : comparison_cells(row))
        {
            ImGui::TableNextColumn();
            ImGui::TextColored(is_missing ? WARNING_COLOR : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                               "%s",
                               cell.c_str());
        }
    }
    ImGui::EndTable();
}

void render_casts_window()
{
    ImGui::SetNextWindowSize(ImVec2(760.0f, 620.0f), ImGuiCond_FirstUseEver);
    auto is_open = true;
    if (ImGui::Begin("Skill Casts###GW2RotaHelper_SkillCasts", &is_open))
    {
        render_casts();
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (ImGui::CollapsingHeader("Memory and RTAPI"))
            render_comparison();
    }
    ImGui::End();

    if (!is_open)
    {
        Settings::TrackSkillCasts = false;
        Settings::Save(Globals::SettingsPath);
    }
}

struct CancelledCast
{
    std::uint32_t skill_id;
    std::chrono::seconds age;
    std::chrono::milliseconds duration;
};

/* Newest first. */
std::vector<CancelledCast> recent_cancelled_casts()
{
    const auto now = std::chrono::steady_clock::now();
    std::vector<CancelledCast> cancelled;
    for (const auto &cast : memory_tracker.Casts())
    {
        const auto age = now - (cast.start + cast.duration);
        if (cast.result == SkillCastResult::Cancelled && age <= CANCELLED_SKILLS_TIME)
            cancelled.push_back({cast.skill_id, std::chrono::duration_cast<std::chrono::seconds>(age), cast.duration});
    }
    return cancelled;
}

void render_cancelled_popup()
{
    const auto casts = recent_cancelled_casts();
    const auto can_be_moved = Globals::RenderData.is_not_ui_adjust_active;
    if (casts.empty() && !can_be_moved)
        return;

    auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar |
                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (!can_be_moved)
        flags |= ImGuiWindowFlags_NoInputs;

    ImGui::SetNextWindowPos(ImVec2(40.0f, 200.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.75f);
    if (ImGui::Begin("###GW2RotaHelper_CancelledSkills", nullptr, flags))
    {
        ImGui::TextColored(CANCELLED_COLOR, "Cancelled skills, last 60s: %d", static_cast<int>(casts.size()));
        if (casts.empty())
            ImGui::TextDisabled("Drag this window to where you want it.");

        if (!casts.empty() && ImGui::BeginTable("CancelledSkills", 3, ImGuiTableFlags_SizingFixedFit))
        {
            const auto icon_size = ImGui::GetTextLineHeight();
            for (const auto &cast : casts)
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const auto skill = Globals::RotationRun.rotation_skills.find(static_cast<SkillID>(cast.skill_id));
                if (skill != Globals::RotationRun.rotation_skills.end() && skill->second.texture != nullptr)
                {
                    ImGui::Image(static_cast<ImTextureID>(skill->second.texture), ImVec2(icon_size, icon_size));
                    ImGui::SameLine();
                }
                ImGui::TextUnformatted(skill_name(cast.skill_id).c_str());
                ImGui::TableNextColumn();
                ImGui::TextDisabled("after %s", milliseconds(cast.duration).c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%llds ago", static_cast<long long>(cast.age.count()));
            }
            ImGui::EndTable();
        }
    }
    ImGui::End();
}
} // namespace

void SkillCasts::Initialize()
{
    for (const auto &[name, callback] : SUBSCRIPTIONS)
        Globals::APIDefs->Events_Subscribe(name, callback);
}

void SkillCasts::Shutdown()
{
    for (const auto &[name, callback] : SUBSCRIPTIONS)
        Globals::APIDefs->Events_Unsubscribe(name, callback);
}

void SkillCasts::Update()
{
    const auto should_track = Settings::TrackSkillCasts || Settings::ShowCancelledSkills;
    if (should_track != is_tracking)
    {
        is_tracking = should_track;
        rtapi_tracker.SetEnabled(is_tracking);
        if (!is_tracking)
            memory_tracker.Stop();
    }

    if (is_tracking)
        memory_tracker.Update();
}

void SkillCasts::RenderOptions()
{
    ImGui::Separator();
    if (ImGui::Checkbox("Cancelled Skills Popup", &Settings::ShowCancelledSkills))
        Settings::Save(Globals::SettingsPath);
    SetTooltip(std::vector{
        std::string{"Lists all skills you cancelled in the last 60 seconds. It is hidden while there are none."},
        std::string{"Enable \"Move UI\" to show it and to drag it around."},
    });

    ImGui::SameLine();
    if (ImGui::Checkbox("Skill Casts Window", &Settings::TrackSkillCasts))
        Settings::Save(Globals::SettingsPath);
    SetTooltip(std::vector{
        std::string{"Tracks all your skill casts and compares them with the RTAPI addon."},
        std::string{"Only reads the memory of the game and changes nothing."},
        std::string{"A cast that is stopped after the skill has already taken effect counts as successful."},
        std::string{"Skills without a cast time may not show up."},
    });
}

void SkillCasts::Render()
{
    if (Settings::TrackSkillCasts)
        render_casts_window();
    if (Settings::ShowCancelledSkills && IsValidMap())
        render_cancelled_popup();
}

#endif
