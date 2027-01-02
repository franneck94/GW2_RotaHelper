#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "nlohmann/json.hpp"

/* Turns a dps.report or Wingman log into a build file of the addon, scripts/get_benchmarks.py does the same for all benchmarks. */
namespace LogImport
{
enum class BenchmarkType
{
    Dps,
    Quickness,
    Alacrity,
};

enum class DamageType
{
    /* what did more damage in the log */
    Auto,
    Power,
    Condition,
};

struct Request
{
    std::string url;
    std::string build_name;
    BenchmarkType benchmark_type = BenchmarkType::Dps;
    DamageType damage_type = DamageType::Auto;
    bool overwrite = false;
};

struct Log
{
    std::string site;
    /* for the browser */
    std::string link;
    /* the JSON of dps.report or the report page of Wingman */
    std::string data_url;
};

struct Build
{
    /* relative to the bench folder */
    std::filesystem::path file;
    nlohmann::json content;
};

enum class State
{
    Idle,
    Running,
    Finished,
    Failed,
};

struct Status
{
    State state = State::Idle;
    std::string message;
    std::filesystem::path file;
};

/* Nothing if it is not a link to a log of dps.report or Wingman. */
[[nodiscard]] std::optional<Log> FindLog(const std::string &url);
/* Reads the JSON or the report page, only with the parts that are needed. Both have the layout of the JSON then. */
[[nodiscard]] nlohmann::json ParseLog(const std::string &text);
/* Throws a std::runtime_error with a message for the user. */
[[nodiscard]] Build Convert(const nlohmann::json &log, const Request &request, const std::string &log_link);

/* Downloads and converts the log in the background. */
void Start(const Request &request, const std::filesystem::path &bench_path);
[[nodiscard]] Status GetStatus();
/* Downloads the benchmark builds of Snow Crows again in the background, shares the status with Start. */
void StartRescan(const std::filesystem::path &bench_path);
/* Cancels a running import or rescan. Call it before the addon is unloaded. */
void Shutdown();
} // namespace LogImport
