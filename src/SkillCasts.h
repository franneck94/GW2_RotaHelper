#pragma once

/* Tracks the own skill casts, only part of debug builds with access to the private GW2_RE submodule. */
namespace SkillCasts
{
#ifdef GW2ROTA_WITH_GW2_RE
/* Call it while the addon loads, RTAPI announces the own character only once per map. */
void Initialize();
/* Call it before the addon is unloaded, no event arrives afterwards. */
void Shutdown();

/* Has to run every frame, also while nothing is shown. */
void Update();
void RenderOptions();
/* The window with all casts and the popup with the cancelled ones. */
void Render();
#else
inline void Initialize()
{
}
inline void Shutdown()
{
}
inline void Update()
{
}
inline void RenderOptions()
{
}
inline void Render()
{
}
#endif
} // namespace SkillCasts
