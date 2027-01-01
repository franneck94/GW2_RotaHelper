#pragma once

#include <array>
#include <format>
#include <string>
#include <vector>

// Printable cheat sheet of a rotation, kept free of addon globals so it can be tested on its own.

enum class PrintCategory
{
    WEAPON,
    AUTO_ATTACK,
    HEAL,
    UTILITY,
    ELITE,
    PROFESSION,
};

// One 0xRRGGBB per PrintCategory in enum order, negative means no color.
using PrintColors = std::array<int, 6>;
inline constexpr auto DEFAULT_PRINT_COLORS = PrintColors{-1, 0xd9d9d9, 0xb7e4a8, 0xffc078, 0xff9a9a, 0x9fcbff};
inline constexpr auto PRINT_CATEGORY_NAMES =
    std::array{"Weapon skill", "Auto attack", "Heal", "Utility", "Elite", "Profession (F)"};

inline constexpr auto DEFAULT_PRINT_FONT_SIZE = 18; // pt
inline constexpr auto DEFAULT_PRINT_SPACING = 4;    // px between the entries of a row

struct PrintStep
{
    std::string text; // keybind, or the skill name if it has none
    PrintCategory category = PrintCategory::WEAPON;
    bool is_swap = false; // weapon swap like, ends the current row
    std::string icon;     // image path relative to the page, shown instead of the text
};

struct PrintRow
{
    std::string label; // weapon or kit the row is played in
    std::vector<PrintStep> steps;
};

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

inline std::string build_print_html(const std::string &title,
                                    const std::vector<PrintRow> &rows,
                                    const PrintColors &colors = DEFAULT_PRINT_COLORS,
                                    const int font_size = DEFAULT_PRINT_FONT_SIZE,
                                    const int spacing = DEFAULT_PRINT_SPACING)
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
                "px;flex:1}.legend{font-size:.67em}\n"
                "img{height:1.8em;width:1.8em;vertical-align:middle}\n"
                ".pre{min-height:16mm;border-bottom:1px solid #999}\n"
                "span{min-width:1.6em;padding:2px 4px;text-align:center;border-radius:4px;white-space:nowrap}\n"
                "</style></head><body>\n<h1>" +
                escape_html(title) + "</h1>\n<p class=\"legend\">";

    for (size_t i = 0; i < colors.size(); ++i)
    {
        if (colors[i] >= 0)
            html += std::format("<span style=\"background:#{:06x}\">{}</span>", colors[i], PRINT_CATEGORY_NAMES[i]);
    }
    html += "</p>\n";
    // left empty to note precasts with a pen
    html += "<div class=\"row\"><div class=\"label\">PRE</div><div class=\"steps pre\"></div></div>\n";

    for (const auto &row : rows)
    {
        html += "<div class=\"row\"><div class=\"label\">" + escape_html(row.label) + "</div><div class=\"steps\">";
        for (size_t i = 0; i < row.steps.size();)
        {
            const auto &step = row.steps[i];
            auto count = size_t{1};
            if (step.category == PrintCategory::AUTO_ATTACK)
            {
                while (i + count < row.steps.size() && row.steps[i + count].category == PrintCategory::AUTO_ATTACK)
                    ++count;
            }

            const auto is_aa = step.category == PrintCategory::AUTO_ATTACK;
            const auto content =
                step.icon.empty()
                    ? escape_html(is_aa ? std::to_string(count) + "xAA" : step.text)
                    : (is_aa ? std::to_string(count) + "x " : std::string{}) + "<img src=\"" + escape_html(step.icon) +
                          "\" alt=\"" + escape_html(step.text) + "\">";
            const auto color = colors[static_cast<size_t>(step.category)];
            const auto style = color >= 0 ? std::format(" style=\"background:#{:06x}\"", color) : std::string{};
            html += "<span" + style + ">" + content + "</span>";
            i += count;
        }
        html += "</div></div>\n";
    }

    return html + "</body></html>\n";
}

// Splits the steps into one row per weapon swap cycle. Long rows wrap in the page itself.
inline std::vector<PrintRow> split_into_print_rows(const std::vector<PrintStep> &steps,
                                                   const std::vector<std::string> &weapons)
{
    auto rows = std::vector<PrintRow>{};
    auto row = PrintRow{};
    auto kit = std::string{};

    const auto flush = [&]() {
        if (row.steps.empty())
            return;
        if (row.label.empty())
            row.label = kit;
        rows.push_back(row);
        row = PrintRow{};
    };

    for (size_t i = 0; i < steps.size(); ++i)
    {
        if (steps[i].is_swap)
        {
            flush();
            // "Weapon Swap" and "Exit ..." do not name what comes next.
            const auto &name = steps[i].text;
            kit = (name == "Weapon Swap" || name.starts_with("Exit")) ? "" : name;
            continue;
        }

        if (row.label.empty() && i < weapons.size() && weapons[i] != "None")
            row.label = weapons[i];
        row.steps.push_back(steps[i]);
    }
    flush();

    return rows;
}
