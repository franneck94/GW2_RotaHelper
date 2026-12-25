#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>

#include "rtapi/RTAPI.hpp"

#include "ArcEvents.h"
#include "RtapiEvents.h"
#include "Settings.h"
#include "Shared.h"
#include "TypesUtils.h"

namespace
{
constexpr auto MAX_PENDING_SKILLS = std::size_t{200};
/* Hits of the same skill closer together belong to the same cast, in milliseconds. */
constexpr auto MAX_HIT_GAP = std::uint64_t{400};
constexpr auto NO_AGENT = std::uint32_t{0};

std::atomic<std::uint32_t> self_id = NO_AGENT;

/* The events come from another thread, but the rotation may only be changed while rendering. */
std::mutex pending_mutex;
std::deque<std::uint32_t> pending_skills;
std::set<std::uint32_t> skills_with_begin_event;
std::map<std::uint32_t, std::uint64_t> last_hit_times;

/* Only used while rendering. */
std::set<SkillID> reported_skills;

template <typename Payload>
const Payload *read_payload(const void *arguments)
{
    const auto *payload = static_cast<const Payload *>(arguments);
    return payload != nullptr && payload->Size >= sizeof(Payload) ? payload : nullptr;
}

void add_skill(const RTAPI::CombatEvent &event, const bool is_begin)
{
    if (!Settings::UseRtapiEvents || event.SkillID == 0 || event.SourceID == NO_AGENT || event.SourceID != self_id)
        return;

    const std::scoped_lock lock(pending_mutex);
    if (is_begin)
    {
        skills_with_begin_event.insert(event.SkillID);
    }
    else
    {
        if (skills_with_begin_event.contains(event.SkillID))
            return;

        auto &last_hit_time = last_hit_times[event.SkillID];
        const auto is_same_cast = event.Time <= last_hit_time + MAX_HIT_GAP;
        last_hit_time = event.Time;
        if (is_same_cast)
            return;
    }

    pending_skills.push_back(event.SkillID);
    if (pending_skills.size() > MAX_PENDING_SKILLS)
        pending_skills.pop_front();
}

std::optional<std::uint32_t> next_skill()
{
    const std::scoped_lock lock(pending_mutex);
    if (pending_skills.empty())
        return std::nullopt;

    const auto skill_id = pending_skills.front();
    pending_skills.pop_front();
    return skill_id;
}

void on_agent_known(void *arguments)
{
    const auto *agent = read_payload<RTAPI::CombatAgent>(arguments);
    if (agent == nullptr)
        return;

    auto agent_id = agent->ID;
    if (agent->IsSelf != 0)
        self_id = agent_id;
    else
        self_id.compare_exchange_strong(agent_id, NO_AGENT);
}

void on_agent_removed(void *arguments)
{
    if (const auto *agent = read_payload<RTAPI::CombatAgent>(arguments))
    {
        auto agent_id = agent->ID;
        self_id.compare_exchange_strong(agent_id, NO_AGENT);
    }
}

void on_skill_begin(void *arguments)
{
    if (const auto *event = read_payload<RTAPI::CombatEvent>(arguments))
        add_skill(*event, true);
}

/* RTAPI sends no begin event for many skills, they are detected by their hits like with arcdps. */
void on_skill_hit(void *arguments)
{
    const auto *event = read_payload<RTAPI::CombatEvent>(arguments);
    if (event != nullptr && event->IsConditionDamage == 0)
        add_skill(*event, false);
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
    EventSubscription{EV_RTAPI_COMBAT_HEALTH, on_skill_hit},
    EventSubscription{EV_RTAPI_COMBAT_BLOCK, on_skill_hit},
    EventSubscription{EV_RTAPI_COMBAT_EVADE, on_skill_hit},
    EventSubscription{EV_RTAPI_COMBAT_MISSED_BY_SOURCE, on_skill_hit},
    EventSubscription{EV_RTAPI_COMBAT_MISSED_TARGET, on_skill_hit},
    EventSubscription{EV_RTAPI_COMBAT_INVULNERABILITY_ABSORB, on_skill_hit},
    EventSubscription{EV_RTAPI_COMBAT_SKILL_ABSORBED, on_skill_hit},
};
} // namespace

void RtapiEv::Initialize()
{
    for (const auto &[name, callback] : SUBSCRIPTIONS)
        Globals::APIDefs->Events_Subscribe(name, callback);
}

void RtapiEv::Shutdown()
{
    for (const auto &[name, callback] : SUBSCRIPTIONS)
        Globals::APIDefs->Events_Unsubscribe(name, callback);
}

void RtapiEv::Update()
{
    if (!Settings::UseRtapiEvents || !Settings::ShowWindow)
    {
        const std::scoped_lock lock(pending_mutex);
        pending_skills.clear();
        return;
    }

    while (const auto raw_skill_id = next_skill())
    {
        const auto skill_id = SafeConvertToSkillID(*raw_skill_id);
        const auto &skill_data_map = Globals::RotationRun.skill_data_map;
        const auto skill_data = skill_data_map.find(skill_id);
        if (skill_data == skill_data_map.end())
            continue;

        reported_skills.insert(skill_id);

        auto data = EvCombatDataPersistent{};
        data.SkillName = skill_data->second.name;
        data.SkillID = skill_id;
        /* the rotation handles only one skill per frame */
        if (ArcEv::OnSkillEvent(data))
            return;
    }
}

bool RtapiEv::IsLoaded()
{
    if (Globals::RTAPIData == nullptr)
        Globals::RTAPIData = static_cast<RTAPI::RealTimeData *>(Globals::APIDefs->DataLink_Get(DL_RTAPI));
    return Globals::RTAPIData != nullptr && Globals::RTAPIData->GameBuild != 0;
}

bool RtapiEv::KnowsOwnCharacter()
{
    return self_id != NO_AGENT;
}

bool RtapiEv::HasReported(const SkillID skill_id)
{
    return Settings::UseRtapiEvents && reported_skills.contains(skill_id);
}
