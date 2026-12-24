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

    return failures;
}
