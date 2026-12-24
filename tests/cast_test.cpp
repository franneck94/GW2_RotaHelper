#include <cstdio>

#include "CombatLogCastTracker.h"

namespace
{
int failures = 0;

void check(const char *name, const bool passed)
{
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", name);
    failures += passed ? 0 : 1;
}

constexpr std::uint32_t SELF = 7;
constexpr std::uint32_t ENEMY = 8;
} // namespace

int main()
{
    using Result = CombatLogCastResult;
    using std::chrono::milliseconds;

    CombatLogCastTracker tracker;
    tracker.AgentKnown(SELF, true);
    tracker.AgentKnown(ENEMY, false);
    tracker.SkillBegin(SELF, 1, 1000);
    check("records nothing while disabled", tracker.Casts().empty());

    tracker.SetEnabled(true);
    check("knows the own character from before", tracker.KnowsOwnCharacter());
    tracker.SkillBegin(ENEMY, 1, 1000);
    check("ignores casts of others", tracker.Casts().empty());

    tracker.SkillBegin(SELF, 1, 1000);
    check("shows a running cast", tracker.Casts().front().result == Result::Running);
    tracker.SkillEnd(SELF, 1, 1750);
    check("ends a cast",
          tracker.Casts().front().result == Result::Ended && tracker.Casts().front().duration == milliseconds(750));

    tracker.SkillBegin(SELF, 2, 2000);
    tracker.Interrupted(ENEMY, 2100);
    check("ignores interrupts of others", tracker.Casts().front().result == Result::Running);
    tracker.Interrupted(SELF, 2300);
    tracker.SkillEnd(SELF, 2, 2301);
    check("keeps an interrupt",
          tracker.Casts().size() == 2 && tracker.Casts().front().result == Result::Interrupted &&
              tracker.Casts().front().duration == milliseconds(300));

    tracker.SkillEnd(SELF, 3, 3000);
    check("shows an end without begin", tracker.Casts().front().result == Result::NoBegin);
    tracker.SkillBegin(SELF, 4, 4000);
    tracker.SkillBegin(SELF, 4, 5000);
    check("shows a begin without end",
          tracker.Casts()[1].result == Result::NoEnd && tracker.Casts()[0].result == Result::Running);

    tracker.SkillHit(ENEMY, 5, 6000);
    check("ignores hits of others", tracker.Casts().front().skill_id == 4);
    tracker.SkillHit(SELF, 5, 6000);
    tracker.SkillHit(SELF, 5, 6150);
    check("makes one cast of hits close together",
          tracker.Casts().size() == 6 && tracker.Casts().front().result == Result::Hit);
    tracker.SkillHit(SELF, 5, 7200);
    check("makes a new cast of a later hit", tracker.Casts().size() == 7);
    tracker.SkillHit(SELF, 4, 7300);
    check("ignores hits of skills with cast events", tracker.Casts().size() == 7);

    tracker.AgentRemoved(SELF);
    check("forgets the character on a map change", !tracker.KnowsOwnCharacter());

    const auto now = std::chrono::steady_clock::now();
    const auto memory_cast = [now](const std::uint32_t skill_id, const int start) {
        return SkillCast{.skill_id = skill_id, .start = now + milliseconds(start)};
    };
    const auto log_cast = [now](const std::uint32_t skill_id, const int start) {
        return CombatLogCast{.skill_id = skill_id, .start = now + milliseconds(start)};
    };

    const auto rows = CompareCasts({memory_cast(1, 5520), memory_cast(1, 5020), memory_cast(2, 0)},
                                   {log_cast(3, 9000), log_cast(1, 5500), log_cast(1, 5000), log_cast(2, 3000)});
    check("makes one row per cast", rows.size() == 5);
    check("sorts the newest first", rows[0].combat_log->skill_id == 3 && !rows[0].memory.has_value());
    check("pairs fast repeated casts in order",
          rows[1].memory->start - rows[1].combat_log->start == milliseconds(20) &&
              rows[2].memory->start - rows[2].combat_log->start == milliseconds(20));
    check("does not pair casts far apart", !rows[3].memory.has_value() && !rows[4].combat_log.has_value());

    const auto finished_cast = [now](const int start) {
        return SkillCast{.skill_id = 1, .start = now + milliseconds(start), .duration = milliseconds(1200)};
    };
    const auto hit = [now](const int start) {
        return CombatLogCast{.skill_id = 1, .result = Result::Hit, .start = now + milliseconds(start)};
    };
    /* the first hit lands while the second cast is already running */
    const auto hit_rows = CompareCasts({finished_cast(1200), finished_cast(0)}, {hit(2700), hit(1500)});
    check("pairs hits with the cast they came from",
          hit_rows.size() == 2 && hit_rows[0].combat_log->start == now + milliseconds(2700) &&
              hit_rows[1].combat_log->start == now + milliseconds(1500));
    check("does not pair a hit before the cast", CompareCasts({finished_cast(1000)}, {hit(900)}).size() == 2);
    check("does not pair a hit long after the cast", CompareCasts({finished_cast(0)}, {hit(3300)}).size() == 2);

    return failures;
}
