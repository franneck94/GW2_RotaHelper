///----------------------------------------------------------------------------------------------------
/// Copyright (c) Raidcore.GG - Licensed under the MIT License.
///
/// Name         :  ArcEvents.h
/// Description  :  Contains the callbacks for ArcDPS.
///----------------------------------------------------------------------------------------------------

#ifndef ARCEVENTS_H
#define ARCEVENTS_H

#include "arcdps/ArcDPS.h"

#include "Types.h"

///----------------------------------------------------------------------------------------------------
/// ArcEv Namespace
///----------------------------------------------------------------------------------------------------
namespace ArcEv
{
void ResetSkillCastTracking();

void OnCombatLocal(void *data);

bool OnCombat(const char *channel,
              ArcDPS::CombatEvent *ev,
              ArcDPS::AgentShort *src,
              ArcDPS::AgentShort *dst,
              char *skillname,
              uint64_t id,
              uint64_t revision);

/* Passes a skill of the own character on to the rotation, if it is a new cast of a known skill. */
bool OnSkillEvent(const EvCombatDataPersistent &data);
} // namespace ArcEv

#endif
