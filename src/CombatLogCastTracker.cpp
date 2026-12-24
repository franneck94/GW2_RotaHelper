#ifdef GW2ROTA_WITH_GW2_RE

#include "CombatLogCastTracker.h"

#include <algorithm>
#include <ranges>
#include <tuple>

namespace
{
constexpr auto MAX_CAST_TIME = std::chrono::seconds(15);
constexpr auto MAX_START_DIFFERENCE = std::chrono::milliseconds(1000);
constexpr auto MAX_HIT_GAP = std::chrono::milliseconds(400);
constexpr auto MAX_HIT_DELAY = std::chrono::milliseconds(2000);

std::chrono::milliseconds elapsed(const std::uint64_t from, const std::uint64_t to)
{
    return std::chrono::milliseconds(to > from ? to - from : 0);
}

/* How badly the casts fit together, nothing if they cannot be the same cast. */
std::optional<std::chrono::steady_clock::duration> cast_distance(const SkillCast &memory,
                                                                 const CombatLogCast &combat_log)
{
    if (memory.skill_id != combat_log.skill_id)
        return std::nullopt;

    if (combat_log.result != CombatLogCastResult::Hit)
    {
        const auto difference = std::chrono::abs(memory.start - combat_log.start);
        return difference <= MAX_START_DIFFERENCE ? std::optional{difference} : std::nullopt;
    }

    if (combat_log.start < memory.start || combat_log.start > memory.start + memory.duration + MAX_HIT_DELAY)
        return std::nullopt;
    const auto effect_time = std::min(memory.effect_time.value_or(memory.duration), memory.duration);
    return std::chrono::abs(combat_log.start - (memory.start + effect_time));
}
} // namespace

void CombatLogCastTracker::AgentKnown(const std::uint32_t agent_id, const bool is_self)
{
    const std::scoped_lock lock(m_mutex);
    if (is_self)
        m_self_id = agent_id;
    else if (m_self_id == agent_id)
        m_self_id.reset();
}

void CombatLogCastTracker::AgentRemoved(const std::uint32_t agent_id)
{
    const std::scoped_lock lock(m_mutex);
    if (m_self_id == agent_id)
        m_self_id.reset();
}

void CombatLogCastTracker::Add(CombatLogCast cast)
{
    m_casts.push_front(cast);
    if (m_casts.size() > MAX_CASTS)
        m_casts.pop_back();
}

void CombatLogCastTracker::SkillBegin(const std::uint32_t source_id,
                                      const std::uint32_t skill_id,
                                      const std::uint64_t time)
{
    const std::scoped_lock lock(m_mutex);
    if (!m_enabled || m_self_id != source_id)
        return;

    m_skills_with_cast_events.insert(skill_id);
    for (auto &cast : m_casts)
    {
        if (cast.skill_id == skill_id && cast.result == CombatLogCastResult::Running)
            cast.result = CombatLogCastResult::NoEnd;
    }
    Add(CombatLogCast{.skill_id = skill_id, .start = std::chrono::steady_clock::now(), .start_time = time});
}

void CombatLogCastTracker::SkillEnd(const std::uint32_t source_id,
                                    const std::uint32_t skill_id,
                                    const std::uint64_t time)
{
    const std::scoped_lock lock(m_mutex);
    if (!m_enabled || m_self_id != source_id)
        return;

    m_skills_with_cast_events.insert(skill_id);
    const auto cast =
        std::ranges::find_if(m_casts, [skill_id](const auto &candidate) { return candidate.skill_id == skill_id; });
    if (cast != m_casts.end() && cast->result == CombatLogCastResult::Running)
    {
        cast->result = CombatLogCastResult::Ended;
        cast->duration = elapsed(cast->start_time, time);
        return;
    }
    /* the end of an interrupted cast is not a cast of its own */
    if (cast != m_casts.end() && cast->result == CombatLogCastResult::Interrupted &&
        elapsed(cast->start_time, time) < MAX_CAST_TIME)
        return;

    Add(CombatLogCast{.skill_id = skill_id,
                      .result = CombatLogCastResult::NoBegin,
                      .start = std::chrono::steady_clock::now(),
                      .start_time = time});
}

void CombatLogCastTracker::SkillHit(const std::uint32_t source_id,
                                    const std::uint32_t skill_id,
                                    const std::uint64_t time)
{
    const std::scoped_lock lock(m_mutex);
    if (!m_enabled || m_self_id != source_id || skill_id == 0 || m_skills_with_cast_events.contains(skill_id))
        return;

    const auto cast = std::ranges::find(m_casts, skill_id, &CombatLogCast::skill_id);
    if (cast != m_casts.end() && elapsed(cast->last_hit_time, time) <= MAX_HIT_GAP)
    {
        cast->last_hit_time = std::max(cast->last_hit_time, time);
        return;
    }

    Add(CombatLogCast{.skill_id = skill_id,
                      .result = CombatLogCastResult::Hit,
                      .start = std::chrono::steady_clock::now(),
                      .start_time = time,
                      .last_hit_time = time});
}

void CombatLogCastTracker::Interrupted(const std::uint32_t target_id, const std::uint64_t time)
{
    const std::scoped_lock lock(m_mutex);
    if (!m_enabled || m_self_id != target_id)
        return;

    const auto cast = std::ranges::find(m_casts, CombatLogCastResult::Running, &CombatLogCast::result);
    if (cast == m_casts.end())
        return;

    cast->result = CombatLogCastResult::Interrupted;
    cast->duration = elapsed(cast->start_time, time);
}

void CombatLogCastTracker::SetEnabled(const bool enabled)
{
    const std::scoped_lock lock(m_mutex);
    m_enabled = enabled;
    if (enabled)
        return;

    for (auto &cast : m_casts)
    {
        if (cast.result == CombatLogCastResult::Running)
            cast.result = CombatLogCastResult::NoEnd;
    }
}

void CombatLogCastTracker::Clear()
{
    const std::scoped_lock lock(m_mutex);
    m_casts.clear();
}

bool CombatLogCastTracker::KnowsOwnCharacter() const
{
    const std::scoped_lock lock(m_mutex);
    return m_self_id.has_value();
}

bool CombatLogCastTracker::IsOwnCharacter(const std::uint32_t agent_id) const
{
    const std::scoped_lock lock(m_mutex);
    return m_self_id == agent_id;
}

std::vector<CombatLogCast> CombatLogCastTracker::Casts() const
{
    const std::scoped_lock lock(m_mutex);
    std::vector<CombatLogCast> casts(m_casts.begin(), m_casts.end());
    const auto now = std::chrono::steady_clock::now();
    for (auto &cast : casts)
    {
        if (cast.result != CombatLogCastResult::Running)
            continue;

        if (now - cast.start > MAX_CAST_TIME)
            cast.result = CombatLogCastResult::NoEnd;
        else
            cast.duration = std::chrono::duration_cast<std::chrono::milliseconds>(now - cast.start);
    }
    return casts;
}

std::vector<CastComparison> CompareCasts(const std::vector<SkillCast> &memory_casts,
                                         const std::vector<CombatLogCast> &combat_log_casts)
{
    std::vector<std::tuple<std::chrono::steady_clock::duration, std::size_t, std::size_t>> candidates;
    for (std::size_t memory = 0; memory < memory_casts.size(); ++memory)
    {
        for (std::size_t combat_log = 0; combat_log < combat_log_casts.size(); ++combat_log)
        {
            if (const auto distance = cast_distance(memory_casts[memory], combat_log_casts[combat_log]))
                candidates.emplace_back(*distance, memory, combat_log);
        }
    }
    std::ranges::sort(candidates);

    std::vector<CastComparison> rows;
    std::vector<bool> memory_used(memory_casts.size());
    std::vector<bool> combat_log_used(combat_log_casts.size());
    for (const auto &[difference, memory, combat_log] : candidates)
    {
        if (memory_used[memory] || combat_log_used[combat_log])
            continue;
        memory_used[memory] = true;
        combat_log_used[combat_log] = true;
        rows.push_back({memory_casts[memory], combat_log_casts[combat_log]});
    }
    for (std::size_t index = 0; index < memory_casts.size(); ++index)
    {
        if (!memory_used[index])
            rows.push_back({memory_casts[index], std::nullopt});
    }
    for (std::size_t index = 0; index < combat_log_casts.size(); ++index)
    {
        if (!combat_log_used[index])
            rows.push_back({std::nullopt, combat_log_casts[index]});
    }

    std::ranges::stable_sort(rows, std::ranges::greater{}, [](const CastComparison &row) {
        return row.memory.has_value() ? row.memory->start : row.combat_log->start;
    });
    return rows;
}

#endif
