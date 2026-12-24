#pragma once

#ifdef GW2ROTA_WITH_GW2_RE

#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

#include "gw2re/game/SkillCastTracker.h"

enum class CombatLogCastResult
{
    Running,
    Ended,
    Interrupted,
    NoEnd,
    NoBegin,
    /* Only known from its hits, start is the time of the first one. */
    Hit,
};

struct CombatLogCast
{
    std::uint32_t skill_id = 0;
    CombatLogCastResult result = CombatLogCastResult::Running;
    std::chrono::steady_clock::time_point start;
    std::uint64_t start_time = 0;
    std::uint64_t last_hit_time = 0;
    std::chrono::milliseconds duration{0};
};

/* Builds a list of the own skill casts from combat log events, without reading memory. Safe from any thread. */
class CombatLogCastTracker
{
public:
    static constexpr std::size_t MAX_CASTS = 200;

    void AgentKnown(std::uint32_t agent_id, bool is_self);
    void AgentRemoved(std::uint32_t agent_id);

    /* Times are Unix timestamps in milliseconds. */
    void SkillBegin(std::uint32_t source_id, std::uint32_t skill_id, std::uint64_t time);
    void SkillEnd(std::uint32_t source_id, std::uint32_t skill_id, std::uint64_t time);
    /* RTAPI sends no begin and end for many skills. Hits shortly after each other count as one cast then. */
    void SkillHit(std::uint32_t source_id, std::uint32_t skill_id, std::uint64_t time);
    void Interrupted(std::uint32_t target_id, std::uint64_t time);

    void SetEnabled(bool enabled);
    void Clear();

    [[nodiscard]] bool KnowsOwnCharacter() const;
    [[nodiscard]] bool IsOwnCharacter(std::uint32_t agent_id) const;
    /* Newest first. */
    [[nodiscard]] std::vector<CombatLogCast> Casts() const;

private:
    void Add(CombatLogCast cast);

    mutable std::mutex m_mutex;
    bool m_enabled = false;
    std::optional<std::uint32_t> m_self_id;
    std::deque<CombatLogCast> m_casts;
    std::set<std::uint32_t> m_skills_with_cast_events;
};

struct CastComparison
{
    std::optional<SkillCast> memory;
    std::optional<CombatLogCast> combat_log;
};

/* Pairs casts of the same skill that started at almost the same time, and hits with the cast they came from.
 * Newest first. */
[[nodiscard]] std::vector<CastComparison> CompareCasts(const std::vector<SkillCast> &memory_casts,
                                                       const std::vector<CombatLogCast> &combat_log_casts);

#endif
