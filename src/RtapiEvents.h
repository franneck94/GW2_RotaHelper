#pragma once

/* Skill detection with the combat events of the RTAPI addon, the alternative to the arcdps events in ArcEvents.h. */
namespace RtapiEv
{
/* Call it while the addon loads, RTAPI announces the own character only once per map. */
void Initialize();
/* Call it before the addon is unloaded, no event arrives afterwards. */
void Shutdown();

/* Has to run every frame, passes the received skills on to the rotation. */
void Update();

/* RTAPI can be loaded after this addon. */
[[nodiscard]] bool IsLoaded();
[[nodiscard]] bool KnowsOwnCharacter();
} // namespace RtapiEv
