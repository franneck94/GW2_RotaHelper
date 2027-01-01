#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "Settings.h"
#include "Shared.h"

const char *SHOW_WINDOW = "ShowWindow";
const char *FILTER_BUFFER = "FilterBuffer";
const char *SHOW_WEAPON_SWAP = "ShowWeaponSwap";
const char *SHOW_KEYBIND = "ShowKeybind";
const char *XML_SETTINGS_FILE = "XmlSettingsFile";
const char *STRICT_MODE_FOR_SKILL_DETECTION = "StrictModeForSkillDetection";
const char *EASY_SKILL_MODE = "EasySkillMode";
const char *VERSION_OF_LAST_BENCH_FILES_UPDATE = "VersionOfLastBenchFilesUpdate";
const char *SKIP_BENCH_FILE_UPDATE = "SkipBenchFileUpdate";
const char *BENCH_UPDATE_FAILED_BEFORE = "BenchUpdateFailedBefore";
const char *WINDOW_SIZE_LEFT = "WindowSizeLeft";
const char *WINDOW_SIZE_RIGHT = "WindowSizeRight";
const char *PRECAST_SKILLS = "PrecastSkills";
const char *UTILITY_SKILL_SLOTS = "UtilitySkillSlots";
const char *CUSTOM_GREY_SKILLS = "CustomGreySkills";
const char *USE_RTAPI_EVENTS = "UseRtapiEvents";
const char *TRACK_SKILL_CASTS = "TrackSkillCasts";
const char *SHOW_CANCELLED_SKILLS = "ShowCancelledSkills";
const char *PRINT_SHEET_COLORS = "PrintSheetColors";
const char *PRINT_SHEET_FONT_SIZE = "PrintSheetFontSize";
const char *PRINT_SHEET_SPACING = "PrintSheetSpacing";
const char *PRINT_SHEET_ROW_LINES = "PrintSheetRowLines";

namespace Settings
{
std::mutex Mutex;
json Settings = json::object();

void Load(std::filesystem::path aPath)
{
    if (!std::filesystem::exists(aPath))
        return;

    Settings::Mutex.lock();
    {
        try
        {
            std::ifstream file(aPath);
            Settings = json::parse(file);
            file.close();
        }
        catch (json::parse_error &ex)
        {
            Globals::APIDefs->Log(LOGL_WARNING, "GW2RotaHelper", "Settings.json could not be parsed.");
            Globals::APIDefs->Log(LOGL_WARNING, "GW2RotaHelper", ex.what());
        }
    }
    Settings::Mutex.unlock();

    /* Widget */
    if (!Settings[SHOW_WINDOW].is_null())
        Settings[SHOW_WINDOW].get_to<bool>(ShowWindow);
    if (!Settings[FILTER_BUFFER].is_null())
    {
        auto filter_str = Settings[FILTER_BUFFER].get<std::string>();
        strncpy_s(FilterBuffer, sizeof(FilterBuffer), filter_str.c_str(), _TRUNCATE);
    }
    if (!Settings[SHOW_WEAPON_SWAP].is_null())
        Settings[SHOW_WEAPON_SWAP].get_to<bool>(ShowWeaponSwap);
    if (!Settings[SHOW_KEYBIND].is_null())
        Settings[SHOW_KEYBIND].get_to<bool>(ShowKeybind);
    if (!Settings[STRICT_MODE_FOR_SKILL_DETECTION].is_null())
        Settings[STRICT_MODE_FOR_SKILL_DETECTION].get_to<bool>(StrictModeForSkillDetection);
    if (!Settings[EASY_SKILL_MODE].is_null())
        Settings[EASY_SKILL_MODE].get_to<bool>(EasySkillMode);
    if (!Settings[VERSION_OF_LAST_BENCH_FILES_UPDATE].is_null())
        Settings[VERSION_OF_LAST_BENCH_FILES_UPDATE].get_to<std::string>(VersionOfLastBenchFilesUpdate);
    if (!Settings[XML_SETTINGS_FILE].is_null())
    {
        auto _XmlSettingsPath = std::string{};
        Settings[XML_SETTINGS_FILE].get_to<std::string>(_XmlSettingsPath);
        XmlSettingsPath = std::filesystem::path{_XmlSettingsPath};
    }
    if (!Settings[SKIP_BENCH_FILE_UPDATE].is_null())
        Settings[SKIP_BENCH_FILE_UPDATE].get_to<bool>(SkipBenchFileUpdate);
    if (!Settings[BENCH_UPDATE_FAILED_BEFORE].is_null())
        Settings[BENCH_UPDATE_FAILED_BEFORE].get_to<bool>(BenchUpdateFailedBefore);

    if (!Settings[WINDOW_SIZE_LEFT].is_null())
        Settings[WINDOW_SIZE_LEFT].get_to<uint32_t>(WindowSizeLeft);
    if (!Settings[WINDOW_SIZE_RIGHT].is_null())
        Settings[WINDOW_SIZE_RIGHT].get_to<uint32_t>(WindowSizeRight);
    if (!Settings[PRECAST_SKILLS].is_null() && Settings[PRECAST_SKILLS].is_object())
        PrecastSkills = Settings[PRECAST_SKILLS].get<std::map<std::string, std::vector<uint32_t>>>();
    if (!Settings[UTILITY_SKILL_SLOTS].is_null() && Settings[UTILITY_SKILL_SLOTS].is_object())
        UtilitySkillSlots = Settings[UTILITY_SKILL_SLOTS].get<std::map<std::string, std::map<std::string, uint32_t>>>();
    if (!Settings[CUSTOM_GREY_SKILLS].is_null() && Settings[CUSTOM_GREY_SKILLS].is_array())
        CustomGreySkills = Settings[CUSTOM_GREY_SKILLS].get<std::set<uint32_t>>();
    if (!Settings[USE_RTAPI_EVENTS].is_null())
        Settings[USE_RTAPI_EVENTS].get_to<bool>(UseRtapiEvents);
    if (!Settings[TRACK_SKILL_CASTS].is_null())
        Settings[TRACK_SKILL_CASTS].get_to<bool>(TrackSkillCasts);
    if (!Settings[SHOW_CANCELLED_SKILLS].is_null())
        Settings[SHOW_CANCELLED_SKILLS].get_to<bool>(ShowCancelledSkills);
    // an older file has less categories, the new ones keep their default
    if (Settings[PRINT_SHEET_COLORS].is_array())
    {
        const auto &saved = Settings[PRINT_SHEET_COLORS];
        for (size_t i = 0; i < saved.size() && i < PrintSheetColors.size(); ++i)
            saved[i].get_to(PrintSheetColors[i]);
    }
    if (!Settings[PRINT_SHEET_FONT_SIZE].is_null())
        Settings[PRINT_SHEET_FONT_SIZE].get_to<int>(PrintSheetFontSize);
    if (!Settings[PRINT_SHEET_SPACING].is_null())
        Settings[PRINT_SHEET_SPACING].get_to<int>(PrintSheetSpacing);
    if (!Settings[PRINT_SHEET_ROW_LINES].is_null())
        Settings[PRINT_SHEET_ROW_LINES].get_to<bool>(PrintSheetRowLines);
}

void Save(std::filesystem::path aPath)
{
    Settings::Mutex.lock();
    {
        Settings[SHOW_WINDOW] = ShowWindow;
        Settings[FILTER_BUFFER] = std::string(FilterBuffer);
        Settings[SHOW_WEAPON_SWAP] = ShowWeaponSwap;
        Settings[SHOW_KEYBIND] = ShowKeybind;
        Settings[XML_SETTINGS_FILE] = XmlSettingsPath.string();
        Settings[STRICT_MODE_FOR_SKILL_DETECTION] = StrictModeForSkillDetection;
        Settings[EASY_SKILL_MODE] = EasySkillMode;
        Settings[VERSION_OF_LAST_BENCH_FILES_UPDATE] = VersionOfLastBenchFilesUpdate;
        Settings[SKIP_BENCH_FILE_UPDATE] = SkipBenchFileUpdate;
        Settings[BENCH_UPDATE_FAILED_BEFORE] = BenchUpdateFailedBefore;
        Settings[WINDOW_SIZE_LEFT] = WindowSizeLeft;
        Settings[WINDOW_SIZE_RIGHT] = WindowSizeRight;
        Settings[PRECAST_SKILLS] = PrecastSkills;
        Settings[UTILITY_SKILL_SLOTS] = UtilitySkillSlots;
        Settings[CUSTOM_GREY_SKILLS] = CustomGreySkills;
        Settings[USE_RTAPI_EVENTS] = UseRtapiEvents;
        Settings[TRACK_SKILL_CASTS] = TrackSkillCasts;
        Settings[SHOW_CANCELLED_SKILLS] = ShowCancelledSkills;
        Settings[PRINT_SHEET_COLORS] = PrintSheetColors;
        Settings[PRINT_SHEET_FONT_SIZE] = PrintSheetFontSize;
        Settings[PRINT_SHEET_SPACING] = PrintSheetSpacing;
        Settings[PRINT_SHEET_ROW_LINES] = PrintSheetRowLines;

        std::ofstream file(aPath);
        file << Settings.dump(1, '\t') << std::endl;
        file.close();
    }
    Settings::Mutex.unlock();

    Load(aPath);
}

void ToggleShowWindow(std::filesystem::path SettingsPath)
{
    ShowWindow = !ShowWindow;
    Settings[SHOW_WINDOW] = ShowWindow;
    Save(Globals::SettingsPath);
}

bool ShowWindow = true;
char FilterBuffer[50] = "";
bool ShowWeaponSwap = false;
bool ShowPreCasts = true;
bool ShowKeybind = false;
bool StrictModeForSkillDetection = false;
bool EasySkillMode = false;
std::filesystem::path XmlSettingsPath;
std::string VersionOfLastBenchFilesUpdate = "0.0.0.0";
bool SkipBenchFileUpdate = false;
bool BenchUpdateFailedBefore = false;
bool UseSkillEvents = false;
bool UseRtapiEvents = false;
uint32_t WindowSizeLeft = 2;
uint32_t WindowSizeRight = 7;
std::map<std::string, std::vector<uint32_t>> PrecastSkills;
std::map<std::string, std::map<std::string, uint32_t>> UtilitySkillSlots;
std::set<uint32_t> CustomGreySkills;
bool TrackSkillCasts = false;
bool ShowCancelledSkills = false;
PrintColors PrintSheetColors = DEFAULT_PRINT_COLORS;
int PrintSheetFontSize = DEFAULT_PRINT_FONT_SIZE;
int PrintSheetSpacing = DEFAULT_PRINT_SPACING;
bool PrintSheetRowLines = true;
} // namespace Settings
