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
    if (log.site != "Snow Crows" && (http_status == HTTP_STATUS_FORBIDDEN || http_status == HTTP_STATUS_NOT_FOUND))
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

struct Rotation
{
    nlohmann::json casts;
    nlohmann::json skill_map;
};

Rotation read_rotation(const nlohmann::json &log, const nlohmann::json &player)
{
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
    return {std::move(rotation), std::move(skill_map)};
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
/* The same as scripts/get_benchmarks.py does. */
struct Benchmark
{
    std::string url_name;
    std::filesystem::path file;
    LogImport::Log log;
    nlohmann::json metadata;
};

/* The page has the links to the logs, so the page of each build is not needed: Snow Crows blocks that many requests. */
std::vector<Benchmark> find_benchmarks(const std::string &page, const std::string &benchmark_type)
{
    constexpr auto title_class = std::string_view{"class=\"font-medium line-clamp-1\""};
    constexpr auto href = std::string_view{"href=\""};

    auto builds = std::vector<Benchmark>{};
    auto names = std::set<std::string>{};
    for (auto title = page.find(title_class); title != std::string::npos; title = page.find(title_class, title + 1))
    {
        const auto tag = page.rfind("<a ", title);
        const auto begin = page.find(href, tag);
        if (tag == std::string::npos || begin == std::string::npos || begin > title)
            continue;
        const auto path =
            page.substr(begin + href.size(), page.find('"', begin + href.size()) - begin - href.size());
        const auto url_name = path.substr(path.find_last_of('/') + 1);
        /* it becomes a file name */
        const auto is_safe = [](const unsigned char c) { return c < 128 && (std::isalnum(c) || c == '-' || c == '_'); };
        if (url_name.empty() || !std::ranges::all_of(url_name, is_safe) || !names.insert(url_name).second)
            continue;

        /* everything up to the next title belongs to this build */
        const auto card = std::string_view{page}.substr(title, page.find(title_class, title + 1) - title);

        auto log = std::optional<LogImport::Log>{};
        if (const auto link = card.find("href=\"https://dps.report/"); link != std::string_view::npos)
        {
            const auto url = card.substr(link + href.size());
            log = LogImport::FindLog(std::string{url.substr(0, url.find('"'))});
        }
        if (!log.has_value())
            continue;

        /* the best result, the other number is what most players reach */
        auto dps = 0;
        if (const auto icon = card.find("fa-angle-double-up"); icon != std::string_view::npos)
        {
            const auto text = card.find("</i>", icon);
            for (auto i = text + 4; text != std::string_view::npos && i < card.size() && card[i] != '<'; ++i)
            {
                if (card[i] >= '0' && card[i] <= '9' && dps < 10'000'000)
                    dps = dps * 10 + (card[i] - '0');
            }
        }

        auto name = url_name;
        auto stem = std::string{};
        auto profession = std::string{"Unknown"};
        auto spec = std::string{};
        auto is_condition = false;
        auto word = std::string{};
        for (auto &c : name)
        {
            const auto is_start = &c == name.data() || c == '-' || *(&c - 1) == ' ';
            stem += c == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (c == '-')
                c = ' ';
            else if (is_start)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        for (const auto c : stem + "_")
        {
            if (c != '_')
            {
                word += c;
                continue;
            }
            is_condition = is_condition || word == "condition" || word == "condi";
            if (const auto found = find_profession(word); found != "Unknown" && spec.empty())
            {
                profession = found;
                spec = word == found ? "" : word;
            }
            word.clear();
        }

        const auto build_type = std::string{is_condition ? "condition" : "power"};
        auto metadata = nlohmann::json{{"name", name},
                                       {"profession", profession},
                                       {"elite_spec", spec},
                                       {"build_type", build_type},
                                       {"benchmark_type", benchmark_type},
                                       {"url", "https://snowcrows.com" + path},
                                       {"dps_report_url", log->link},
                                       {"overall_dps", nullptr}};
        if (dps > 0)
            metadata["overall_dps"] = dps;

        builds.push_back({url_name,
                          std::filesystem::path{benchmark_type} / build_type / (stem + "_v4.json"),
                          *log,
                          std::move(metadata)});
    }
    return builds;
}

/* True if the file of the build was written. */
bool update_benchmark(const Benchmark &benchmark,
                      const std::filesystem::path &bench_path,
                      const std::stop_token &stop_token)
{
    const auto path = bench_path / benchmark.file;
    auto old = nlohmann::json{};
    if (auto file = std::ifstream{path, std::ios::binary})
        old = nlohmann::json::parse(file, nullptr, false);

    auto build = old;
    /* the log is only downloaded again if the benchmark has a new one */
    const auto has_same_log =
        old.is_object() && old.contains("buildMetadata") &&
        old["buildMetadata"].value("dps_report_url", std::string{}) == benchmark.log.link;
    if (!has_same_log)
    {
        const auto log = LogImport::ParseLog(download_log(benchmark.log, stop_token));
        auto [rotation, skill_map] = read_rotation(log, find_player(log));

        /* the keys of the utility skills are not part of the log, keep the known ones */
        auto keys = nlohmann::json::object();
        for (const auto *slot : {"slot_6", "slot_7", "slot_8", "slot_9", "slot_0"})
        {
            auto icon_id = -1;
            if (old.is_object() && old.contains("SkillKeyMapping"))
                icon_id = old["SkillKeyMapping"].value(slot, -1);
            keys[slot] = skill_map.contains("s" + std::to_string(icon_id)) ? icon_id : -1;
        }
        build = {{"rotation", nlohmann::json::array({std::move(rotation)})},
                 {"skillMap", std::move(skill_map)},
                 {"SkillKeyMapping", std::move(keys)}};
    }
    build["buildMetadata"] = benchmark.metadata;
    if (build == old)
        return false;

    /* the old file stays if writing fails */
    std::filesystem::create_directories(path.parent_path());
    auto temp_path = path;
    temp_path += ".tmp";
    auto file = std::ofstream{temp_path, std::ios::binary};
    file << build.dump(2);
    file.close();
    if (!file)
        throw std::runtime_error("The build could not be saved.");
    std::filesystem::rename(temp_path, path);
    return true;
}

void rescan(const std::stop_token &stop_token, const std::filesystem::path &bench_path)
{
    try
    {
        auto benchmarks = std::vector<Benchmark>{};
        for (const auto &[type, query] : {std::pair{"dps", "none"},
                                          std::pair{"quick", "quickness"},
                                          std::pair{"alac", "alacrity"}})
        {
            const auto page = download_log({.site = "Snow Crows",
                                            .link = {},
                                            .data_url = std::string{"https://snowcrows.com/benchmarks?b="} + query},
                                           stop_token);
            auto found = find_benchmarks(page, type);
            if (found.empty())
                throw std::runtime_error("No logs found, the page of Snow Crows was probably changed.");
            std::ranges::move(found, std::back_inserter(benchmarks));
        }

        auto updated = 0;
        auto failed = 0;
        for (auto i = std::size_t{0}; i < benchmarks.size() && !stop_token.stop_requested(); ++i)
        {
            set_status(LogImport::State::Running,
                       "Checking build " + std::to_string(i + 1) + " of " + std::to_string(benchmarks.size()) + "...");
            try
            {
                updated += update_benchmark(benchmarks[i], bench_path, stop_token) ? 1 : 0;
            }
            catch (const std::exception &)
            {
                ++failed;
            }
        }

        set_status(LogImport::State::Finished,
                   std::to_string(updated) + " builds updated, " + std::to_string(failed) + " failed.",
                   bench_path);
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
    auto [rotation, skill_map] = read_rotation(log, player);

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

void LogImport::StartRescan(const std::filesystem::path &bench_path)
{
    if (GetStatus().state == State::Running)
        return;

    set_status(State::Running, "Reading Snow Crows...");
    worker = std::jthread{[bench_path](const std::stop_token &stop_token) { rescan(stop_token, bench_path); }};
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
