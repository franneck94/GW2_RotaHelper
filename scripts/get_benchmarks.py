"""
Create the build files of the addon from the Snow Crows benchmarks.

Reads the benchmark pages for the links to the dps.report logs, downloads the logs as JSON and writes them to data/bench.
Builds whose log did not change are not downloaded again. No browser is needed.

The addon converts the logs of its users in the same way, see src/LogImport.cpp.
"""

import argparse
import json
import logging
import re
import sys
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime
from operator import itemgetter
from pathlib import Path
from typing import Any

import requests
from bs4 import BeautifulSoup


ROOT = Path(__file__).resolve().parent.parent
SNOW_CROWS = "https://snowcrows.com"
BUILD_TITLE = "a.font-medium.line-clamp-1[href]"
BENCHMARK_PAGES = {"dps": "none", "quick": "quickness", "alac": "alacrity"}
HEADERS = {"User-Agent": "Mozilla/5.0"}
TIMEOUT = 60
WORKERS = 4

ICON_ID_WEAPON_SWAP = 9999
SLOTS = ("slot_6", "slot_7", "slot_8", "slot_9", "slot_0")
PROFESSIONS = {
    "guardian": ("dragonhunter", "firebrand", "willbender", "luminary"),
    "warrior": ("berserker", "spellbreaker", "bladesworn", "paragon"),
    "engineer": ("scrapper", "holosmith", "mechanist", "amalgam"),
    "ranger": ("druid", "soulbeast", "untamed", "galeshot"),
    "thief": ("daredevil", "deadeye", "specter", "antiquary"),
    "elementalist": ("tempest", "weaver", "catalyst", "evoker"),
    "mesmer": ("chronomancer", "mirage", "virtuoso", "troubadour"),
    "necromancer": ("reaper", "scourge", "harbinger", "ritualist"),
    "revenant": ("herald", "renegade", "vindicator", "conduit"),
}

logger = logging.getLogger("get_benchmarks")


def get(url: str) -> requests.Response:
    response = requests.get(url, headers=HEADERS, timeout=TIMEOUT)
    response.raise_for_status()
    return response


def class_of(words: list[str]) -> tuple[str, str]:
    """Return the profession and the elite specialization, which is empty for core builds."""
    for profession, elite_specs in PROFESSIONS.items():
        for word in words:
            if word in elite_specs:
                return profession, word
    return next((word for word in words if word in PROFESSIONS), "Unknown"), ""


def find_builds(benchmark_type: str) -> list[dict[str, Any]]:
    """
    Read all builds of a benchmark page.

    The page already has the links to the logs, so do not open the page of each build: Snow Crows blocks that many requests.
    """
    page = BeautifulSoup(get(f"{SNOW_CROWS}/benchmarks?b={BENCHMARK_PAGES[benchmark_type]}").text, "html.parser")
    builds = {}
    for title in page.select(BUILD_TITLE):
        path = str(title["href"])
        url_name = path.rstrip("/").rsplit("/", 1)[-1]
        words = url_name.split("-")
        profession, elite_spec = class_of(words)

        card = title
        while card.parent and len(card.parent.select(BUILD_TITLE)) == 1:
            card = card.parent
        link = card.select_one('a[href*="dps.report/"]')
        # the best result, the other number is what most players reach
        dps_icon = card.select_one("i.fa-angle-double-up")
        dps = re.sub(r"\D", "", dps_icon.parent.get_text()) if dps_icon and dps_icon.parent else ""

        builds[url_name] = {
            "name": url_name.replace("-", " ").title(),
            "profession": profession,
            "elite_spec": elite_spec,
            "build_type": "condition" if {"condition", "condi"} & set(words) else "power",
            "benchmark_type": benchmark_type,
            "url": SNOW_CROWS + path,
            "url_name": url_name,
            "dps_report": str(link["href"]) if link else None,
            "overall_dps": int(dps) if dps else None,
        }

    if not any(build["dps_report"] for build in builds.values()):
        msg = f"No {benchmark_type} logs found, the page of Snow Crows was probably changed"
        raise RuntimeError(msg)
    return list(builds.values())


def read_manual_builds(path: Path) -> list[dict[str, Any]]:
    builds = json.loads(path.read_text(encoding="utf-8"))
    for build in builds:
        build["build_type"] = "condition" if build["build_type"].startswith("condi") else "power"
    return builds


def icon_id_of(skill: dict[str, Any]) -> int:
    """The addon identifies skills by the number of their icon."""
    url = skill.get("icon", "")
    if "guildwars2.com" not in url:
        return 0
    if "Weapon_Swap_Button" in url:
        return ICON_ID_WEAPON_SWAP
    # mostly .../12345.png, otherwise the last number of the link like in Dodge.png
    return int(re.findall(r"\d+", url)[-1])


def is_dropped_cast(skill_name: str, cast: dict[str, Any]) -> bool:
    is_cancelled = cast.get("timeGained", 0) < 0
    if not is_cancelled or skill_name == "Arc Lightning":
        return False
    # the hits before the cancel count for this auto attack
    return skill_name != "Spatial Surge" or cast["duration"] < 300


def find_player(log: dict[str, Any]) -> dict[str, Any]:
    players = [player for player in log["players"] if not player.get("friendlyNPC")]
    return next((player for player in players if player["name"] == log.get("recordedBy")), players[0])


def convert(log: dict[str, Any], build: dict[str, Any], slots: dict[str, str]) -> dict[str, Any]:
    rotation: list[list[Any]] = []
    skill_map: dict[str, dict[str, Any]] = {}
    for entry in find_player(log)["rotation"]:
        skill = log["skillMap"].get(f"s{entry['id']}", {})
        icon_id = icon_id_of(skill)
        casts = [cast for cast in entry["skills"] if not is_dropped_cast(skill.get("name", ""), cast)]
        if icon_id == 0 or not casts:
            continue

        # time in seconds, icon, duration in milliseconds, status and quickness, which the addon does not use
        rotation.extend([cast["castTime"] / 1000, icon_id, float(cast["duration"]), 1, 1.0] for cast in casts)
        skill_map.setdefault(
            f"s{icon_id}",
            {"name": skill["name"], "icon": skill["icon"], "traitProc": False, "gearProc": False},
        )

    if not rotation:
        msg = "The log has no rotation"
        raise ValueError(msg)
    rotation.sort(key=itemgetter(0))
    return {
        "rotation": [rotation],
        "skillMap": skill_map,
        "SkillKeyMapping": {slot: int(slots[slot]) if f"s{slots.get(slot)}" in skill_map else -1 for slot in SLOTS},
        "buildMetadata": metadata_of(build),
    }


def metadata_of(build: dict[str, Any]) -> dict[str, Any]:
    keys = ("name", "profession", "elite_spec", "build_type", "benchmark_type", "url")
    return {key: build[key] for key in keys} | {
        "dps_report_url": build["dps_report"],
        "overall_dps": build["overall_dps"],
    }


def update_build(build: dict[str, Any], slots: dict[str, str], output_dir: Path, force: bool) -> str:
    """Write the file of the build and return what happened to it."""
    if not build["dps_report"]:
        return "without a log"

    file_name = re.sub(r"\W+", "_", build["url_name"].lower()).strip("_") + "_v4.json"
    path = output_dir / build["benchmark_type"] / build["build_type"] / file_name
    old = json.loads(path.read_text(encoding="utf-8")) if path.exists() else None

    if old and not force and old["buildMetadata"]["dps_report_url"] == build["dps_report"]:
        new = old | {"buildMetadata": metadata_of(build)}
    else:
        log_id = build["dps_report"].rstrip("/").rsplit("/", 1)[-1]
        new = convert(get(f"https://dps.report/getJson?permalink={log_id}").json(), build, slots)
    if new == old:
        return "unchanged"

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(new, indent=2, ensure_ascii=False), encoding="utf-8", newline="\n")
    return "updated" if old else "new"


def update_build_date(header: Path) -> None:
    content = header.read_bytes().decode("utf-8")
    today = datetime.now().strftime("%Y-%m-%d")  # noqa: DTZ005
    header.write_bytes(re.sub(r'(#define\s+BUILD_DATE\s+)"[^"]*"', rf'\1"{today}"', content).encode("utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--manual", action="store_true", help="use internal_data/manual_log_list.json, not Snow Crows")
    parser.add_argument("--force", action="store_true", help="also convert the logs again that did not change")
    parser.add_argument("--output", type=Path, default=ROOT / "data" / "bench", help="default: data/bench")
    arguments = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(levelname)s: %(message)s")

    if arguments.manual:
        builds = read_manual_builds(ROOT / "internal_data" / "manual_log_list.json")
    else:
        builds = [build for benchmark_type in BENCHMARK_PAGES for build in find_builds(benchmark_type)]
    all_slots = json.loads((ROOT / "internal_data" / "html" / "skill_mappings.json").read_text(encoding="utf-8"))

    def update(build: dict[str, Any]) -> str:
        slots = all_slots.get(f"{build['benchmark_type']}-{build['url_name']}", {})
        try:
            return update_build(build, slots, arguments.output, arguments.force)
        except (requests.RequestException, KeyError, IndexError, ValueError) as error:
            logger.error("%s: %s: %s", build["name"], type(error).__name__, error)
            return "failed"

    with ThreadPoolExecutor(WORKERS) as executor:
        results = list(executor.map(update, builds))
    for build, result in zip(builds, results, strict=True):
        if result != "unchanged":
            logger.info("%-13s %s %s", result, build["benchmark_type"], build["name"])
    logger.info("%s", ", ".join(f"{results.count(result)} {result}" for result in dict.fromkeys(results)))

    if {"new", "updated"} & set(results) and arguments.output == parser.get_default("output"):
        update_build_date(ROOT / "src" / "Version.h")
    return 1 if "failed" in results else 0


if __name__ == "__main__":
    sys.exit(main())
