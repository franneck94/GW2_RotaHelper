#ifndef SETTINGS_H
#define SETTINGS_H

#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <map>
#include <vector>

#include "nlohmann/json.hpp"
using json = nlohmann::json;

#include "mumble/Mumble.h"
#include "nexus/Nexus.h"
#include "rtapi/RTAPI.hpp"

#include "RotationPrint.h"

extern const char *SHOW_WINDOW;
extern const char *FILTER_BUFFER;
extern const char *SHOW_WEAPON_SWAP;
extern const char *SHOW_KEYBIND;
extern const char *XML_SETTINGS_FILE;
extern const char *STRICT_MODE_FOR_SKILL_DETECTION;
extern const char *EASY_SKILL_MODE;
extern const char *VERSION_OF_LAST_BENCH_FILES_UPDATE;
extern const char *SKIP_BENCH_FILE_UPDATE;
extern const char *BENCH_UPDATE_FAILED_BEFORE;
extern const char *WINDOW_SIZE_LEFT;
extern const char *WINDOW_SIZE_RIGHT;
extern const char *PRECAST_SKILLS;
extern const char *UTILITY_SKILL_SLOTS;
extern const char *CUSTOM_GREY_SKILLS;
extern const char *USE_RTAPI_EVENTS;
extern const char *TRACK_SKILL_CASTS;
extern const char *SHOW_CANCELLED_SKILLS;
extern const char *PRINT_SHEET_COLORS;
extern const char *PRINT_SHEET_FONT_SIZE;
extern const char *PRINT_SHEET_SPACING;
extern const char *PRINT_SHEET_ROW_LINES;

namespace Settings
{
extern std::mutex Mutex;
extern json Settings;

void Load(std::filesystem::path aPath);
void Save(std::filesystem::path aPath);
void ToggleShowWindow(std::filesystem::path SettingsPath);

extern bool ShowWindow;
extern char FilterBuffer[50];
extern bool ShowWeaponSwap;
extern bool ShowKeybind;
extern bool StrictModeForSkillDetection;
extern bool EasySkillMode;
extern std::filesystem::path XmlSettingsPath;
extern std::string VersionOfLastBenchFilesUpdate;
extern bool SkipBenchFileUpdate;
extern bool BenchUpdateFailedBefore;
extern bool ShowPreCasts;
extern bool UseSkillEvents;
/* detects skills with RTAPI instead of arcdps */
extern bool UseRtapiEvents;
extern uint32_t WindowSizeLeft;
extern uint32_t WindowSizeRight;
extern std::map<std::string, std::vector<uint32_t>> PrecastSkills;
extern std::map<std::string, std::map<std::string, uint32_t>> UtilitySkillSlots;
extern std::set<uint32_t> CustomGreySkills;
extern bool TrackSkillCasts;
extern bool ShowCancelledSkills;
extern PrintColors PrintSheetColors;
extern int PrintSheetFontSize;
extern int PrintSheetSpacing;
extern bool PrintSheetRowLines;
} // namespace Settings

#endif
