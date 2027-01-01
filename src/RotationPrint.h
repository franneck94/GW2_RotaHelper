#pragma once

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ElementSkills.h"

// Printable cheat sheet of a rotation, kept free of addon globals so it can be tested on its own.

enum class PrintCategory
{
    WEAPON,
    AUTO_ATTACK,
    HEAL,
    UTILITY,
    ELITE,
    PROFESSION,
    BOMB,    // engineer kit
    GRENADE, // engineer kit
    FLAMETHROWER, // engineer kit
};

// One 0xRRGGBB per PrintCategory in enum order, negative means no color.
using PrintColors = std::array<int, 9>;
inline constexpr auto DEFAULT_PRINT_COLORS = PrintColors{-1, 0xd9d9d9, 0xb7e4a8, 0xffc078, 0xff9a9a, 0x9fcbff, 0xd7b5ff, 0x9fe8e0, 0xffe066};
inline constexpr auto PRINT_CATEGORY_NAMES =
    std::array{"Weapon skill", "Auto attack", "Heal", "Utility", "Elite", "Profession (F)", "Bomb", "Grenade", "Flamethrower"};

inline constexpr auto DEFAULT_PRINT_FONT_SIZE = 18; // pt
inline constexpr auto DEFAULT_PRINT_SPACING = 4;    // px between the entries of a row

struct PrintStep
{
    std::string text; // keybind, or the skill name if it has none
    PrintCategory category = PrintCategory::WEAPON;
    bool is_swap = false; // weapon swap like, ends the current row
    std::string icon;     // image path relative to the page, shown instead of the text
    bool is_kit_auto_attack = false; // auto attack which keeps the color of its kit
    std::optional<ElementSkill> element{}; // Weaver weapon skill
    int dual_attunement = -1;              // element of a "Dual X Attunement" swap
    int attunement = -1;                   // element of a Weaver "X Attunement" swap
    bool in_split = false;                 // cast during a Chronomancer Continuum Split
};

struct PrintRow
{
    std::string label; // weapon or kit the row is played in
    std::vector<PrintStep> steps;
};

// Only for engineers, other professions have skills with these words too.
inline PrintCategory engineer_kit_category(const std::string &skill_name, const PrintCategory fallback)
{
    if (skill_name.find("Grenade") != std::string::npos)
        return PrintCategory::GRENADE;
    if (skill_name.find("Bomb") != std::string::npos)
        return PrintCategory::BOMB;
    // the flamethrower skills do not carry the kit in their name
    for (const auto *name : {"Flame Jet", "Flame Blast", "Air Blast", "Napalm", "Smoke Vent"})
    {
        if (skill_name == name)
            return PrintCategory::FLAMETHROWER;
    }
    return fallback;
}

inline std::string escape_html(const std::string &text)
{
    auto out = std::string{};
    for (const auto c : text)
    {
        if (c == '&')
            out += "&amp;";
        else if (c == '<')
            out += "&lt;";
        else if (c == '>')
            out += "&gt;";
        else if (c == '"')
            out += "&quot;";
        else
            out += c;
    }
    return out;
}

// Auto attacks are filler, missing or moving one matters half as much as any other skill.
inline double step_weight(const PrintStep &step)
{
    return step.is_kit_auto_attack || step.category == PrintCategory::AUTO_ATTACK ? 0.5 : 1.0;
}

// 0 to 1, how much of two rows is the same presses in the same order.
inline double row_similarity(const PrintRow &a, const PrintRow &b)
{
    auto total = 0.0;
    for (const auto *row : {&a, &b})
        for (const auto &step : row->steps)
            total += step_weight(step);
    if (total == 0.0)
        return 1.0;

    // heaviest common subsequence, so one extra auto attack does not shift everything
    auto common = std::vector<double>(b.steps.size() + 1, 0.0);
    for (const auto &step : a.steps)
    {
        auto diagonal = 0.0;
        for (size_t i = 1; i <= b.steps.size(); ++i)
        {
            const auto above = common[i];
            common[i] = (std::max)(common[i], common[i - 1]);
            if (step.text == b.steps[i - 1].text)
                common[i] = (std::max)(common[i], diagonal + step_weight(step));
            diagonal = above;
        }
    }

    return 2.0 * common.back() / total;
}

// Average similarity of every loop of a weapon to the one "distance" loops before, -1 if there are too few.
inline double loop_similarity(const std::vector<const PrintRow *> &loops, const size_t distance)
{
    if (loops.size() <= distance)
        return -1.0;

    auto sum = 0.0;
    for (auto i = distance; i < loops.size(); ++i)
        sum += row_similarity(*loops[i - distance], *loops[i]);

    return sum / static_cast<double>(loops.size() - distance);
}

// The rows which are enough to play the whole rotation: the opener and one loop of each weapon, two if it
// alternates. Empty if not every weapon repeats itself at least 90% alike.
inline std::vector<size_t> find_loop_rows(const std::vector<PrintRow> &rows)
{
    // the opener is not part of any loop
    auto weapons = std::map<std::string, std::vector<const PrintRow *>>{};
    for (size_t i = 1; i < rows.size(); ++i)
        weapons[rows[i].label].push_back(&rows[i]);
    if (weapons.empty())
        return {};

    auto result = std::vector<size_t>{0};
    for (const auto &[weapon, loops] : weapons)
    {
        auto period = size_t{1};
        if (loop_similarity(loops, 1) < 0.9)
            period = 2;
        if (loop_similarity(loops, period) < 0.9)
            return {};

        // of the loops which take turns, the one most like the others
        for (size_t turn = 0; turn < period; ++turn)
        {
            auto best = turn;
            auto best_sum = -1.0;
            for (auto i = turn; i < loops.size(); i += period)
            {
                auto sum = 0.0;
                for (auto j = turn; j < loops.size(); j += period)
                    sum += row_similarity(*loops[i], *loops[j]);
                if (sum > best_sum)
                {
                    best = i;
                    best_sum = sum;
                }
            }
            result.push_back(static_cast<size_t>(loops[best] - rows.data()));
        }
    }

    // in the order they are played
    std::sort(result.begin(), result.end());
    return result;
}

inline std::string build_loop_estimate(const std::vector<PrintRow> &rows)
{
    auto weapons = std::map<std::string, std::vector<const PrintRow *>>{};
    for (const auto &row : rows)
        weapons[row.label].push_back(&row);

    auto html = std::string{};
    for (const auto &[weapon, loops] : weapons)
    {
        const auto every = loop_similarity(loops, 1);
        if (every < 0.0)
            continue;

        html += std::format("{} ({} loops): every loop {:.0f}% alike", escape_html(weapon), loops.size(), every * 100);
        if (const auto second = loop_similarity(loops, 2); second >= 0.0)
            html += std::format(", every 2nd {:.0f}% alike", second * 100);
        html += "<br>";
    }

    return html.empty() ? html : "<p class=\"legend\"><span>" + html + "</span></p>\n";
}

inline std::string build_print_html(const std::string &title,
                                    const std::vector<PrintRow> &rows,
                                    const PrintColors &colors = DEFAULT_PRINT_COLORS,
                                    const int font_size = DEFAULT_PRINT_FONT_SIZE,
                                    const int spacing = DEFAULT_PRINT_SPACING,
                                    const bool row_lines = true,
                                    const size_t cycles_per_line = 1)
{
    auto html = std::string{"<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>"} + escape_html(title) +
                "</title><style>\n"
                "*{-webkit-print-color-adjust:exact;print-color-adjust:exact}\n"
                "@page{margin:10mm}body{font:bold " +
                std::to_string(font_size) +
                "pt sans-serif;margin:0}h1{font-size:1.1em}\n"
                ".row{display:flex;gap:8px;margin-bottom:10px;break-inside:avoid}\n"
                ".label{flex:0 0 38mm;font-size:.78em;overflow-wrap:anywhere;border:1px solid #333;border-radius:8px;text-align:center;"
                "align-self:flex-start;padding:2px}\n"
                ".steps,.legend{display:flex;flex-wrap:wrap;gap:" +
                std::to_string(spacing) +
                "px;flex:1;align-items:center}.legend{font-size:.67em}.legend span{text-align:left;white-space:normal}\n"
                "img{height:1.8em;width:1.8em;vertical-align:middle}\n"
                ".sheet{display:inline-block;min-width:50%}\n"
                ".split{display:flex;flex-wrap:wrap;gap:" +
                std::to_string(spacing) +
                "px;align-items:center;border:3px solid #8e44ad;border-radius:8px;background:#f1e4fa;padding:2px}\n"
                ".tag{border:1px solid #333;font-size:.6em;margin-left:10px}\n"
                ".label:empty{border:0}.lines .row{border-bottom:1px solid #999;padding-bottom:6px}\n"
                ".pre{min-height:1.4em}.sheet:not(.lines) .pre{border-bottom:1px solid #999}\n"
                "span{padding:2px 3px;text-align:center;border-radius:4px;white-space:nowrap}\n"
                // without a box the padding would only add to the spacing
                ".steps span:not([style]){padding:2px 0}\n"
                "</style></head><body>\n<h1>" +
                escape_html(title) + "</h1>\n<p class=\"legend\">";

    for (size_t i = 0; i < colors.size(); ++i)
    {
        // the kit colors are only explained if the rotation uses them
        auto used = i < static_cast<size_t>(PrintCategory::BOMB);
        for (const auto &row : rows)
            for (const auto &step : row.steps)
                used = used || static_cast<size_t>(step.category) == i;

        if (used && colors[i] >= 0)
            html += std::format("<span style=\"background:#{:06x}\">{}</span>", colors[i], PRINT_CATEGORY_NAMES[i]);
    }
    html += "</p>\n";
#ifdef _DEBUG
    html += build_loop_estimate(rows);
#endif
    html += std::string{"<div class=\"sheet"} + (row_lines ? " lines" : "") + "\">\n";
    // left empty to note precasts with a pen
    html += "<div class=\"row\"><div class=\"label\">PRE</div><div class=\"steps pre\"></div></div>\n";

    for (size_t index = 0; index < rows.size(); ++index)
    {
        const auto &row = rows[index];
        // a line starts with the label of its first cycle, the others get theirs in between
        if (index % cycles_per_line == 0)
            html += "<div class=\"row\"><div class=\"label\">" + escape_html(row.label) + "</div><div class=\"steps\">";
        else if (!row.label.empty())
            html += "<span class=\"tag\">" + escape_html(row.label) + "</span>";
        auto in_split = false;
        for (size_t i = 0; i < row.steps.size();)
        {
            const auto &step = row.steps[i];
            if (step.in_split != in_split)
            {
                in_split = step.in_split;
                html += in_split ? "<div class=\"split\">" : "</div>";
            }
            auto count = size_t{1};
            const auto is_auto_attack = [](const PrintStep &s) {
                return s.is_kit_auto_attack || s.category == PrintCategory::AUTO_ATTACK;
            };
            const auto is_aa = is_auto_attack(step);
            if (is_aa)
            {
                while (i + count < row.steps.size() && is_auto_attack(row.steps[i + count]) &&
                       row.steps[i + count].category == step.category && row.steps[i + count].in_split == step.in_split)
                    ++count;
            }

            const auto times = is_aa && count > 1 ? "x" + std::to_string(count) : std::string{};
            const auto content = step.icon.empty()
                                     ? escape_html(is_aa ? "AA" + times : step.text)
                                     : "<img src=\"" +
                                           escape_html(step.icon) + "\" alt=\"" + escape_html(step.text) + "\">" + times;
            const auto color = colors[static_cast<size_t>(step.category)];
            const auto style = color >= 0 ? std::format(" style=\"background:#{:06x}\"", color) : std::string{};
            html += "<span" + style + ">" + content + "</span>";
            i += count;
        }
        if (in_split)
            html += "</div>";
        if (index % cycles_per_line == cycles_per_line - 1 || index + 1 == rows.size())
            html += "</div></div>\n";
    }

    return html + "</div></body></html>\n";
}

// Which elements a Weaver has in the main and off hand, -1 if not known yet.
struct WeaverState
{
    int primary = -1;
    int secondary = -1;

    // The logs lack most attunement swaps, so the weapon skills have to tell them.
    // A swap puts the old main hand element into the off hand.
    WeaverState after(const ElementSkill &skill) const
    {
        auto next = *this;
        if (skill.first != skill.second) // dual skill, has both elements
        {
            const auto has = [&](const int e) { return e == skill.first || e == skill.second; };
            const auto other = [&](const int e) { return e == skill.first ? skill.second : skill.first; };
            if ((primary < 0 || has(primary)) && (secondary < 0 || has(secondary)) && primary != secondary)
            {
                if (primary < 0)
                    next.primary = secondary < 0 ? skill.first : other(secondary);
                next.secondary = other(next.primary);
            }
            else if (has(primary))
                next = {other(primary), primary};
            else
                next = {skill.first, skill.second};
        }
        else if (skill.slot == 3) // only there if both hands have the same element
            next = {skill.first, skill.first};
        else if (skill.slot < 3)
        {
            if (primary != skill.first)
                next = {skill.first, primary < 0 ? secondary : primary};
        }
        else if (secondary != skill.first)
        {
            if (secondary >= 0)
                next.primary = -1; // swapped, the new main hand element is not seen yet
            next.secondary = skill.first;
        }
        return next;
    }

    // true if next is another attunement and not only more knowledge about this one
    bool is_left_by(const WeaverState &next) const
    {
        return (primary >= 0 && primary != next.primary) || (secondary >= 0 && secondary != next.secondary);
    }

    std::string label() const
    {
        static constexpr const char *NAMES[] = {"Fire", "Water", "Air", "Earth"};
        if (primary < 0 && secondary < 0)
            return "";
        return std::string{primary < 0 ? "?" : NAMES[primary]} + "/" + (secondary < 0 ? "?" : NAMES[secondary]);
    }
};

// Splits the steps into one row per weapon swap cycle. Long rows wrap in the page itself.
inline std::vector<PrintRow> split_into_print_rows(const std::vector<PrintStep> &steps,
                                                   const std::vector<std::string> &weapons)
{
    auto rows = std::vector<PrintRow>{};
    auto row = PrintRow{};
    auto kit = std::string{};
    auto weaver = WeaverState{};

    const auto flush = [&]() {
        if (row.steps.empty())
            return;
        if (!weaver.label().empty())
            row.label = weaver.label();
        // an Elementalist cycle is named by its attunement, not by the weapon
        // on Weaver the element alone says too little, its label with both hands stays
        if (kit.ends_with(" Attunement") && weaver.label().empty())
            row.label = kit.substr(0, kit.find(' '));
        if (row.label.empty())
            row.label = kit;
        // some logs only have a "Weapon Swap" into a kit, its skills still tell which one
        for (const auto &step : row.steps)
        {
            if (row.label.empty() && step.category >= PrintCategory::BOMB)
                row.label = step.category == PrintCategory::FLAMETHROWER
                                ? "Flamethrower"
                                : std::string{PRINT_CATEGORY_NAMES[static_cast<size_t>(step.category)]} + " Kit";
        }
        rows.push_back(row);
        row = PrintRow{};
    };

    for (size_t i = 0; i < steps.size(); ++i)
    {
        if (steps[i].is_swap)
        {
            flush();
            if (const auto element = steps[i].dual_attunement; element >= 0)
                weaver = {element, element};
            else if (const auto main_hand = steps[i].attunement; main_hand >= 0)
                weaver = {main_hand, weaver.primary}; // the old main hand element moves to the off hand
            // "Weapon Swap" and "Exit ..." do not name what comes next.
            const auto &name = steps[i].text;
            kit = (name == "Weapon Swap" || name.starts_with("Exit")) ? "" : name;
            continue;
        }

        if (steps[i].element)
        {
            const auto next = weaver.after(*steps[i].element);
            if (weaver.is_left_by(next))
                flush();
            weaver = next;
        }

        if (row.label.empty() && i < weapons.size() && weapons[i] != "None")
            row.label = weapons[i];
        row.steps.push_back(steps[i]);
    }
    flush();

    return rows;
}
