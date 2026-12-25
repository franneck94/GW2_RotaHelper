#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "nlohmann/json.hpp"

/* Turns a dps.report log into a build file of the addon, scripts/get_benchmarks.py does the same for all benchmarks. */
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

/* The last part of a dps.report link, nothing if it is another link. */
[[nodiscard]] std::optional<std::string> GetLogID(const std::string &url);
/* Reads the answer of dps.report, only with the parts that are needed. */
[[nodiscard]] nlohmann::json ParseLog(const std::string &text);
/* Throws a std::runtime_error with a message for the user. */
[[nodiscard]] Build Convert(const nlohmann::json &log, const Request &request, const std::string &log_id);

/* Downloads and converts the log in the background. */
void Start(const Request &request, const std::filesystem::path &bench_path);
[[nodiscard]] Status GetStatus();
/* Cancels a running import. Call it before the addon is unloaded. */
void Shutdown();
} // namespace LogImport
