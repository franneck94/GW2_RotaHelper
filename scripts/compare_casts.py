"""Compares the "Copy list" text of GW2 RotaHelper with an arcdps log.

1. Turn on arcdps logging. In the Skill Casts window (debug builds only), tick "Track my skill casts" and press "Clear list".
2. Fight a training golem until arcdps writes a log. Complete some casts, stop some right away, and dodge out of some just after the hit.
3. Press "Copy list" and save the text as casts.txt.
4. Run: python compare_casts.py casts.txt log.zevtc

Rows marked DIFFERENT have another result than in arcdps.
"""
import argparse
import csv
import difflib
import struct
import sys
import zipfile

POINT_OF_VIEW, ANIMATION_START, ANIMATION_STOP = 13, 67, 68
SKILL_STARTS = {1, 4, 5}
ARCDPS_RESULTS = {3: "fired", 4: "cancelled", 5: "completed", 6: "fired"}
OUR_RESULTS = {"Success (completed)": "completed", "Success (fired)": "fired", "Cancelled": "cancelled", "Casting": "running"}


def read_log(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as archive:
            data = archive.read(archive.namelist()[0])
    else:
        with open(path, "rb") as file:
            data = file.read()
    if data[:4] != b"EVTC" or data[12] != 1:
        raise ValueError(f"{path} is not an arcdps log with event revision 1")
    offset = 16
    agent_count, = struct.unpack_from("<I", data, offset)
    offset += 4 + agent_count * 96
    skill_count, = struct.unpack_from("<I", data, offset)
    offset += 4
    names = {}
    for index in range(skill_count):
        skill_id, name = struct.unpack_from("<i64s", data, offset + index * 68)
        names[skill_id] = name.split(b"\0")[0].decode("utf-8", "replace")
    offset += skill_count * 68
    return data[4:12].decode("ascii"), names, data[offset:offset + (len(data) - offset) // 64 * 64]


def arcdps_casts(events, names):
    own_agent, casts, running = None, [], {}
    for time, source, _, value, buff_damage, _, skill_id, *rest in struct.iter_unpack("<QQQiiII4H16B", events):
        result, activation, state = rest[6], rest[7], rest[12]
        if state == POINT_OF_VIEW:
            own_agent = source
        elif state == ANIMATION_START:
            cast = dict(agent=source, time=time, id=skill_id, name=names.get(skill_id, ""), effect=value, result="running", progress=None)
            running[source] = cast
            if result in SKILL_STARTS:
                casts.append(cast)
        elif state == ANIMATION_STOP and source in running:
            cast = running.pop(source)
            cast.update(result=ARCDPS_RESULTS.get(activation, f"unknown ({activation})"), progress=buff_damage, duration=value)
    if own_agent is None:
        raise ValueError("the log does not say who recorded it")
    return sorted((cast for cast in casts if cast["agent"] == own_agent), key=lambda cast: cast["time"])


def our_casts(path):
    with open(path, encoding="utf-8-sig", newline="") as file:
        rows = list(csv.DictReader(file, delimiter="\t", quoting=csv.QUOTE_NONE))
    if not rows or "Takes Effect After" not in rows[0]:
        raise ValueError(f"{path} is not the text of the \"Copy list\" button of this version")
    number = lambda text: int(text.split()[0]) if text and text[0].isdigit() else None
    casts = [dict(id=int(row["Skill ID"]), name=row["Skill"], result=OUR_RESULTS.get(row["Result"], row["Result"]), effect=number(row["Takes Effect After"]),
                  progress=number(row["Progress"]), status=row["Status"]) for row in rows]
    return casts[::-1]


def compare(ours, theirs):
    matcher = difflib.SequenceMatcher(None, [cast["id"] for cast in ours], [cast["id"] for cast in theirs], autojunk=False)
    counts = dict(matched=0, same_result=0, same_success=0, same_effect=0, only_ours=0, only_arcdps=0)
    print(f"{'skill':>7}  {'name':28} {'HelperBox':11} {'arcdps':11} {'effect after':>15} {'progress':>13}  note")
    for tag, our_begin, our_end, their_begin, their_end in matcher.get_opcodes():
        if tag == "equal":
            for our, their in zip(ours[our_begin:our_end], theirs[their_begin:their_end]):
                counts["matched"] += 1
                if "running" in (our["result"], their["result"]):
                    note = "still running at the end"
                else:
                    counts["same_result"] += our["result"] == their["result"]
                    same_success = (our["result"] == "cancelled") == (their["result"] == "cancelled")
                    counts["same_success"] += same_success
                    note = "" if same_success else f"DIFFERENT, status {our['status']}"
                same_effect = our["effect"] is not None and abs(our["effect"] - their["effect"]) <= 1
                counts["same_effect"] += same_effect
                note += "" if same_effect else " (effect time differs)"
                print(f"{our['id']:>7}  {(our['name'] or their['name'])[:28]:28} {our['result']:11} {their['result']:11} {str(our['effect']):>6} / {their['effect']:<6} {str(our['progress']):>5} / {str(their['progress']):<5}  {note}")
        else:
            for label, key, casts in (("only in HelperBox", "only_ours", ours[our_begin:our_end]), ("only in arcdps", "only_arcdps", theirs[their_begin:their_end])):
                counts[key] += len(casts)
                for cast in casts:
                    print(f"{cast['id']:>7}  {cast['name'][:28]:28} {cast['result'] if key == 'only_ours' else '-':11} {cast['result'] if key == 'only_arcdps' else '-':11} {'':15} {'':13}  {label}")
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("casts", help='text file with the content of "Copy list"')
    parser.add_argument("log", help="arcdps log, .zevtc or .evtc")
    arguments = parser.parse_args()
    build, names, events = read_log(arguments.log)
    theirs, ours = arcdps_casts(events, names), our_casts(arguments.casts)
    print(f"arcdps build {build}: {len(theirs)} casts, HelperBox: {len(ours)} casts\n")
    if not theirs:
        print("The log has no casts of the player who recorded it. Logs from before arcdps changed its cast events in 2026 cannot be read.")
        return 1
    counts = compare(ours, theirs)
    print("\n" + ", ".join(f"{key.replace('_', ' ')}: {value}" for key, value in counts.items()))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, IndexError, struct.error, zipfile.BadZipFile) as error:
        sys.exit(f"error: {error}")
