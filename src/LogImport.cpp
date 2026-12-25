#include <windows.h>

#include <wininet.h>
#pragma comment(lib, "wininet.lib")

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "FileUtils.h"
#include "LogImport.h"
#include "TypesUtils.h"

namespace
{
constexpr auto ICON_ID_WEAPON_SWAP = 9999;
constexpr auto MAX_LOG_SIZE = std::size_t{100 * 1024 * 1024};
constexpr auto MAX_FILE_NAME_LENGTH = std::size_t{80};
constexpr auto CONNECT_TIMEOUT_MS = DWORD{15'000};
/* dps.report can take a while for old logs */
constexpr auto RECEIVE_TIMEOUT_MS = DWORD{60'000};

std::jthread worker;
std::mutex status_mutex;
LogImport::Status status;

void set_status(const LogImport::State state, std::string message, std::filesystem::path file = {})
{
    const std::scoped_lock lock(status_mutex);
    status = LogImport::Status{state, std::move(message), std::move(file)};
}

class InternetHandle
{
public:
    explicit InternetHandle(const HINTERNET handle) : m_handle(handle)
    {
    }
    ~InternetHandle()
    {
        Close();
    }
    InternetHandle(const InternetHandle &) = delete;
    InternetHandle &operator=(const InternetHandle &) = delete;

    /* Also makes a request of another thread that still waits for an answer return. */
    void Close()
    {
        if (const auto handle = m_handle.exchange(nullptr))
            InternetCloseHandle(handle);
    }
    [[nodiscard]] HINTERNET Get() const
    {
        return m_handle;
    }

private:
    std::atomic<HINTERNET> m_handle;
};

std::string download_log(const LogImport::Log &log, const std::stop_token &stop_token)
{
    auto session = InternetHandle{InternetOpenA("Mozilla/5.0", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0)};
    const auto cancel = std::stop_callback{stop_token, [&session] { session.Close(); }};

    auto connect_timeout = CONNECT_TIMEOUT_MS;
    auto receive_timeout = RECEIVE_TIMEOUT_MS;
    InternetSetOptionA(session.Get(), INTERNET_OPTION_CONNECT_TIMEOUT, &connect_timeout, sizeof(connect_timeout));
    InternetSetOptionA(session.Get(), INTERNET_OPTION_RECEIVE_TIMEOUT, &receive_timeout, sizeof(receive_timeout));

    constexpr auto flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES;
    const auto request = InternetHandle{InternetOpenUrlA(session.Get(), log.data_url.c_str(), nullptr, 0, flags, 0)};
    if (request.Get() == nullptr)
        throw std::runtime_error(log.site + " cannot be reached.");

    auto http_status = DWORD{0};
    auto http_status_size = static_cast<DWORD>(sizeof(http_status));
    HttpQueryInfoA(request.Get(),
                   HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
                   &http_status,
                   &http_status_size,
                   nullptr);
    if (http_status == HTTP_STATUS_FORBIDDEN || http_status == HTTP_STATUS_NOT_FOUND)
        throw std::runtime_error(log.site + " does not know this log.");
    if (http_status != HTTP_STATUS_OK)
        throw std::runtime_error(log.site + " answered with the error " + std::to_string(http_status) + ".");

    auto text = std::string{};
    auto buffer = std::array<char, 64 * 1024>{};
    auto bytes_read = DWORD{0};
    do
    {
        if (!InternetReadFile(request.Get(), buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read))
            throw std::runtime_error("The download was interrupted.");
        text.append(buffer.data(), bytes_read);
        if (text.size() > MAX_LOG_SIZE)
            throw std::runtime_error("The log is too big.");
    } while (bytes_read > 0);
    return text;
}

/* Raid logs are huge, so everything that is not needed is thrown away while reading. */
nlohmann::json parse_needed_parts(const std::string_view text)
{
    static const auto log_keys = std::set<std::string>{"players", "skillMap", "recordedBy", "phases"};
    static const auto section_keys = std::map<std::string, std::set<std::string>>{
        {"players", {"name", "profession", "friendlyNPC", "rotation", "dpsAll", "isFake", "details"}},
        {"phases", {"duration", "dpsStats"}}};

    auto section = std::string{};
    const auto keep = [&section](const int depth, const nlohmann::json::parse_event_t event, nlohmann::json &value) {
        if (event != nlohmann::json::parse_event_t::key)
            return true;

        const auto &key = value.get_ref<const std::string &>();
        if (depth == 1)
        {
            section = key;
            return log_keys.contains(key);
        }
        const auto needed = section_keys.find(section);
        if (depth == 3 && needed != section_keys.end())
            return needed->second.contains(key);
        /* the details of a player */
        return depth != 4 || section != "players" || key == "rotation";
    };
    return nlohmann::json::parse(text, keep);
}

/* Brings the data of a report page into the layout of the JSON of dps.report. */
nlohmann::json from_report(const nlohmann::json &report)
{
    constexpr auto INTERRUPTED_CAST = 2;

    const auto &whole_fight = report.at("phases").at(0);
    const auto seconds = (std::max)(whole_fight.at("duration").get<double>(), 1.0) / 1000.0;
    auto players = nlohmann::json::array();
    for (auto idx = std::size_t{0}; idx < report.at("players").size(); ++idx)
    {
        const auto &player = report.at("players").at(idx);
        if (player.value("isFake", false))
            continue;

        auto rotation = nlohmann::json::array();
        for (const auto &cast : player.at("details").at("rotation").at(0))
        {
            auto skill = nlohmann::json::object();
            skill["castTime"] = std::llround(cast.at(0).get<double>() * 1000.0);
            skill["duration"] = std::llround(cast.at(2).get<double>());
            skill["timeGained"] = cast.at(3).get<int>() == INTERRUPTED_CAST ? -1 : 0;
            rotation.push_back({{"id", cast.at(1)}, {"skills", nlohmann::json::array({std::move(skill)})}});
        }

        const auto &damage = whole_fight.at("dpsStats").at(idx);
        auto dps = nlohmann::json::object();
        dps["dps"] = std::llround(damage.at(0).get<double>() / seconds);
        dps["powerDps"] = std::llround(damage.at(1).get<double>() / seconds);
        dps["condiDps"] = std::llround(damage.at(2).get<double>() / seconds);
        players.push_back({{"name", player.at("name")},
                           {"profession", player.at("profession")},
                           {"rotation", std::move(rotation)},
                           {"dpsAll", nlohmann::json::array({std::move(dps)})}});
    }
    return {{"players", std::move(players)},
            {"skillMap", report.at("skillMap")},
            {"recordedBy", report.value("recordedBy", std::string{})}};
}

/* The addon identifies skills by the number of their icon. */
int icon_id_of(const nlohmann::json &skill)
{
    const auto url = skill.value("icon", std::string{});
    if (!url.contains("guildwars2.com"))
        return 0;
    if (url.contains("Weapon_Swap_Button"))
        return ICON_ID_WEAPON_SWAP;

    /* mostly .../12345.png, otherwise the last number of the link like in Dodge.png */
    static const auto last_number = std::regex{R"((\d+)\D*$)"};
    auto match = std::smatch{};
    if (!std::regex_search(url, match, last_number) || match[1].length() > 9)
        return 0;
    return std::stoi(match[1].str());
}

bool is_dropped_cast(const std::string &skill_name, const std::int64_t duration_ms, const std::int64_t time_gained_ms)
{
    const auto is_cancelled = time_gained_ms < 0;
    if (!is_cancelled || skill_name == "Arc Lightning")
        return false;
    /* the hits before the cancel count for this auto attack */
    return skill_name != "Spatial Surge" || duration_ms < 300;
}

const nlohmann::json &find_player(const nlohmann::json &log)
{
    const auto recorded_by = log.value("recordedBy", std::string{});
    const nlohmann::json *first_player = nullptr;
    for (const auto &player : log.at("players"))
    {
        if (player.value("friendlyNPC", false))
            continue;
        if (player.value("name", std::string{}) == recorded_by)
            return player;
        if (first_player == nullptr)
            first_player = &player;
    }

    if (first_player == nullptr)
        throw std::runtime_error("The log has no player.");
    return *first_player;
}

std::string find_profession(const std::string &spec)
{
    for (auto id = static_cast<std::uint32_t>(ProfessionID::GUARDIAN);
         id <= static_cast<std::uint32_t>(ProfessionID::REVENANT);
         ++id)
    {
        const auto profession_id = static_cast<ProfessionID>(id);
        const auto profession = to_lowercase(profession_to_string(profession_id));
        const auto elite_specs = get_elite_specs_for_profession(profession_id);
        if (spec == profession || std::ranges::contains(elite_specs, spec))
            return profession;
    }
    return "Unknown";
}

/* Named like the benchmarks, for example condition_alacrity_evoker_pistol_warhorn. */
std::string file_stem(const LogImport::Request &request, const std::string &damage_type, const std::string &spec)
{
    auto stem = damage_type;
    if (request.benchmark_type == LogImport::BenchmarkType::Quickness)
        stem += "_quickness";
    else if (request.benchmark_type == LogImport::BenchmarkType::Alacrity)
        stem += "_alacrity";
    stem += "_" + spec;

    const auto known_words =
        std::set<std::string>{"power", "condition", "condi", "quickness", "quick", "alacrity", "alac", spec};
    auto word = std::string{};
    for (const auto character : request.build_name + " ")
    {
        const auto letter = static_cast<unsigned char>(character);
        if (letter < 128 && std::isalnum(letter))
        {
            word += static_cast<char>(std::tolower(letter));
            continue;
        }
        if (!word.empty() && !known_words.contains(word))
            stem += "_" + word;
        word.clear();
    }
    return stem.substr(0, MAX_FILE_NAME_LENGTH);
}

void import_log(const std::stop_token &stop_token,
                const LogImport::Request &request,
                const LogImport::Log &link,
                const std::filesystem::path &bench_path)
{
    try
    {
        const auto log = LogImport::ParseLog(download_log(link, stop_token));
        const auto build = LogImport::Convert(log, request, link.link);
        const auto path = bench_path / build.file;
        if (std::filesystem::exists(path) && !request.overwrite)
            throw std::runtime_error("There is already a build with this name.");

        std::filesystem::create_directories(path.parent_path());
        auto file = std::ofstream{path, std::ios::binary};
        file << build.content.dump(2);
        file.close();
        if (!file)
            throw std::runtime_error("The build could not be saved.");

        set_status(LogImport::State::Finished, "Saved as " + build.file.string(), path);
    }
    catch (const nlohmann::json::exception &)
    {
        set_status(LogImport::State::Failed, link.site + " sent an unexpected answer.");
    }
    catch (const std::exception &error)
    {
        set_status(LogImport::State::Failed, error.what());
    }
}
} // namespace

std::optional<LogImport::Log> LogImport::FindLog(const std::string &url)
{
    static const auto dps_report =
        std::regex{R"(^\s*(?:https?://)?(?:www\.|[ab]\.)?dps\.report/([\w-]+)/?(?:[?#]\S*)?\s*$)", std::regex::icase};
    /* also /classic/log/ and the page that is embedded there */
    static const auto wingman = std::regex{
        R"(^\s*(?:https?://)?(?:www\.)?gw2wingman\.nevermindcreations\.de/(?:classic/)?log(?:Content)?/(\w(?:[\w.-]|%[\da-f]{2})*)/?(?:[?#]\S*)?\s*$)",
        std::regex::icase};

    auto match = std::smatch{};
    if (std::regex_match(url, match, dps_report))
        return Log{.site = "dps.report",
                   .link = "https://dps.report/" + match[1].str(),
                   .data_url = "https://dps.report/getJson?permalink=" + match[1].str()};
    if (std::regex_match(url, match, wingman))
        return Log{.site = "Wingman",
                   .link = "https://gw2wingman.nevermindcreations.de/log/" + match[1].str(),
                   .data_url = "https://gw2wingman.nevermindcreations.de/logContent/" + match[1].str()};
    return std::nullopt;
}

nlohmann::json LogImport::ParseLog(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && text[first] == '{')
        return parse_needed_parts(text);

    /* the data of a report page is a single line of its script */
    constexpr auto marker = std::string_view{"_logData = "};
    const auto line = text.find(marker);
    if (line == std::string::npos)
        throw std::runtime_error("There is no log under this link.");
    const auto begin = line + marker.size();
    const auto end = text.rfind('}', text.find('\n', begin));
    if (text[begin] != '{' || end == std::string::npos || end < begin)
        throw std::runtime_error("The format of this log is not supported.");
    return from_report(parse_needed_parts(std::string_view{text}.substr(begin, end - begin + 1)));
}

LogImport::Build LogImport::Convert(const nlohmann::json &log, const Request &request, const std::string &log_link)
{
    const auto &player = find_player(log);
    if (!player.contains("rotation"))
        throw std::runtime_error("The log has no rotation.");

    struct Cast
    {
        std::int64_t time_ms;
        std::int64_t duration_ms;
        int icon_id;
    };
    auto casts = std::vector<Cast>{};
    auto skill_map = nlohmann::json::object();
    for (const auto &entry : player.at("rotation"))
    {
        const auto skill = log.at("skillMap").find("s" + std::to_string(entry.at("id").get<std::int64_t>()));
        if (skill == log.at("skillMap").end())
            continue;
        const auto icon_id = icon_id_of(*skill);
        if (icon_id == 0)
            continue;

        const auto skill_name = skill->value("name", std::string{"Unknown"});
        for (const auto &cast : entry.at("skills"))
        {
            const auto duration_ms = cast.at("duration").get<std::int64_t>();
            if (is_dropped_cast(skill_name, duration_ms, cast.value("timeGained", std::int64_t{0})))
                continue;

            casts.push_back({cast.at("castTime").get<std::int64_t>(), duration_ms, icon_id});
            const auto key = "s" + std::to_string(icon_id);
            if (!skill_map.contains(key))
                skill_map[key] = {{"name", skill_name},
                                  {"icon", skill->at("icon")},
                                  {"traitProc", false},
                                  {"gearProc", false}};
        }
    }
    if (casts.empty())
        throw std::runtime_error("The log has no rotation.");
    std::ranges::stable_sort(casts, {}, &Cast::time_ms);

    auto rotation = nlohmann::json::array();
    for (const auto &cast : casts)
        rotation.push_back(
            {static_cast<double>(cast.time_ms) / 1000.0, cast.icon_id, static_cast<double>(cast.duration_ms), 1, 1.0});

    const auto &dps = player.at("dpsAll").at(0);
    const auto is_condition = request.damage_type == DamageType::Auto
                                  ? dps.value("condiDps", 0) > dps.value("powerDps", 0)
                                  : request.damage_type == DamageType::Condition;
    const auto damage_type = std::string{is_condition ? "condition" : "power"};
    const auto spec = to_lowercase(player.at("profession").get<std::string>());
    const auto profession = find_profession(spec);
    const auto stem = file_stem(request, damage_type, spec);

    constexpr auto benchmark_types = std::array{"dps", "quick", "alac"};
    const auto title = format_build_name(stem);
    return Build{
        .file = std::filesystem::path{"custom"} / damage_type / (stem + "_v4.json"),
        .content = {{"rotation", nlohmann::json::array({std::move(rotation)})},
                    {"skillMap", std::move(skill_map)},
                    {"SkillKeyMapping",
                     {{"slot_6", -1}, {"slot_7", -1}, {"slot_8", -1}, {"slot_9", -1}, {"slot_0", -1}}},
                    {"buildMetadata",
                     {{"name", title.substr(title.find_first_not_of(' '))},
                      {"profession", profession},
                      {"elite_spec", spec == profession ? "" : spec},
                      {"build_type", damage_type},
                      {"benchmark_type", benchmark_types[static_cast<std::size_t>(request.benchmark_type)]},
                      {"url", ""},
                      {"dps_report_url", log_link},
                      {"overall_dps", dps.value("dps", 0)}}}},
    };
}

void LogImport::Start(const Request &request, const std::filesystem::path &bench_path)
{
    if (GetStatus().state == State::Running)
        return;

    const auto log = FindLog(request.url);
    if (!log.has_value())
    {
        set_status(State::Failed, "This is not a link to a dps.report or Wingman log.");
        return;
    }
    if (request.build_name.find_first_not_of(' ') == std::string::npos)
    {
        set_status(State::Failed, "The build needs a name.");
        return;
    }

    set_status(State::Running, "Converting the log...");
    worker = std::jthread{[request, log = *log, bench_path](const std::stop_token &stop_token) {
        import_log(stop_token, request, log, bench_path);
    }};
}

LogImport::Status LogImport::GetStatus()
{
    const std::scoped_lock lock(status_mutex);
    return status;
}

void LogImport::Shutdown()
{
    /* waits for the thread, its code is gone after the addon is unloaded */
    worker = std::jthread{};
}
