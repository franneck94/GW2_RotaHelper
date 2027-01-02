<!-- markdownlint-disable MD033  -->
# GW2 Rotation Helper - Master Your Rotation at the Training Golem

This tool shows in-game the rotation from the Snow Crows benchmark DPS reports.  
It will show the last skills, the current skill, and the next skills.  
Depending on which skill the user activates, the GUI will proceed onwards in the rotation.

<img src="./media/example.png" alt="Example Screenshot" width="550" height="600" />

## ✨ Installation Guide

0. **Install Latest VC Redist**: Install from [here](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-170#latest-supported-redistributable-version)
1. **Install Nexus**: Install Nexus Addon Manager
2. **Install ArcDPS**: Install arcdps via the Nexus Addon Library
   - Optional: Install the RealTime API addon (RTAPI) to detect skills with it instead, see "Detect skills with" in the options
3. **Install this Addon**: Via the Nexus Addon Library

## 🎯 User Guide

#### Printing a Rotation

The `Print` button in the keybind overview opens a colour coded rotation sheet to print. The icon overview can be printed too, and `Print Settings` in both windows changes font size, spacing, row lines and colors.

#### Selecting a Rotation

- The addon ships exported benchmark rotations from the Snow Crows [website](https://snowcrows.com/benchmarks).
- You can input a filter text; otherwise, all builds are listed for the currently selected profession.

<div align="left" style="margin-left:50px;">
   <img src="./media/Filter.png" alt="Example Screenshot" />
</div>

<div align="left" style="margin-left:50px;">
   <img src="./media/selection.png" alt="Example Screenshot" />
</div>

- Skill names and cast times are shown on hover

<div align="left" style="margin-left:50px;">
   <img src="./media/NameAndTime.png" alt="Example Screenshot" />
</div>

#### Important Notes

- This addon does not do any memory reading by itself it just uses the public ArcDPS API which has its limitations (see [here](#arcdps-public-api-limitations))
- The rotation starts at the first time point where damage is dealt to the enemy; However, the user can manually add pre-cast skills
- The addon works best in english text language

#### Visual Learning System

- White Border: Current skill to cast
- Orange Border: Auto-attack skills
- Greyed Icons: Skills that do no damage or are not forwarded by the public ArcDPS API (see [here](#arcdps-public-api-limitations) again). With the skill detection of the RTAPI addon only weapon swaps, dodges and the skills of the easy mode are greyed

<div align="left" style="margin-left:50px;">
   <img src="./media/CurrentSkillBorder.png" alt="Current Skill Border" style="display:inline-block; margin-right:10px;" />
   <img src="./media/AutoAttackBorder.png" alt="Auto Attack Border" style="display:inline-block;" />
    <img src="./media/GreyedOutSkill.png" alt="Greyed Out Skill" style="display:inline-block; margin-right:10px;" />
</div>

#### Features and Options

<div align="left" style="margin-left:50px;">
   <img src="./media/options.png" alt="Example Screenshot" />
</div>

Note: Most features and settings have a detailed tooltip if you hover over it in-game.

#### Move UI

When enabled you can move and resize the ui elements of the rotation icons.  
Or you can Ctrl + double click these elements to turn this on.

##### Keybinds

- The first step is to export your keybinds to a file. For that go into gthe GW2 keybind settings and click export at the bottom right.
- You can turn on the option to show the default keybinds for the skills.

<div align="left" style="margin-left:50px;">
   <img src="./media/default_keybinds.png" alt="Example Screenshot" />
</div>

- Furthermore, you can even load in your custom keybinds via the XML file in:  
C:\Users\XXX\Documents\Guild Wars 2\InputBinds

<div align="left" style="margin-left:50px;">
   <img src="./media/user_keybinds.png" alt="Example Screenshot" />
</div>

When the Keybind option is activated also the number of an auto attack in aa-chain is shown:

<div align="left" style="margin-left:50px;">
   <img src="./media/aa_chain.png" alt="Example Screenshot" />
</div>

NOTE: The keybinds are just a visual and are not connected to the skill detection logic.

##### Rotation Skill Mappings List

Show all keybinds (skills) in a condensed overview.  
A newline indicates a weapon swap.

<div align="left" style="margin-left:50px;">
   <img src="./media/rotation_keybinds.png" alt="Example Screenshot" />
</div>

Show all skill icons in a condensed overview.  
A newline indicates a weapon swap.

<div align="left" style="margin-left:50px;">
   <img src="./media/icon_overview.png" alt="Example Screenshot" />
</div>

##### SC Build Info

You can copy the following with your default browser:

- Link to the SC Build Guide
- Link to the Dps.Report

##### Rotation Settings

- Strict Rotation: Every skill has to match, so there is no room for skill swapping like 2->3 instead of 3->2.
  - Not recommended for most builds.
- Easy Skill Mode: On certain classes, some skills are not shown
  - Recommanded if you are very new to a build

Regular Mode:

<div align="left" style="margin-left:50px;">
   <img src="./media/mech_with_f.png" alt="Example Screenshot" />
</div>

Easy Mode:

<div align="left" style="margin-left:50px;">
   <img src="./media/mech_without_f.png" alt="Example Screenshot" />
</div>

List of Builds for Easy Mode:

- Power Tempest Sword Dagger
- Condition Weaver Scepter Warhorn
- Power Weaver Sword Dagger
- Power Luminary Spear Greatsword
- Power Scrapper Hammer
- Condition Mechanist One Kit Spear

#### Tested Builds

In general, you can see in-game the state of a build.

- Good Working builds are marked <span style="color: #009220ff">green</span>
- Okay working builds are marked <span style="color: #DAA520">yellow</span>
- Poorly working builds are marked <span style="color: #ffa200ff">orange</span>
- Not yet tested builds are marked with a ❔
- Very bad working builds are not shown, these are any builds of:
  - Mirage
  - Bladesworn
  - Antiquary

<div align="left" style="margin-left:50px;">
   <img src="./media/build_categories.png" alt="Example Screenshot" />
</div>

#### Updating the benchmarks

Click on `Rescan Benchmarks` below the build selection to download the latest builds from [Snow Crows](https://snowcrows.com/benchmarks).
Only builds with a new log are downloaded again, so the first time can take a few minutes.

Notes:

- Reload a build to see its new rotation.
- The keys of your utility skills are not part of the log. They are kept if the new log still has the skill, new builds have none.
- The next update of the benchmark files by the addon replaces the rescanned builds.

#### Converting your own logs

You can create a build from any [dps.report](https://dps.report) or [Wingman](https://gw2wingman.nevermindcreations.de) log in the game:

1. Click on `Import Log` below the build selection
2. Paste the link of your log, for example `https://dps.report/opVW-20260605-150808_golem`
3. Enter a name for the build, the specialization is added by itself
4. Select if it is a DPS, quickness or alacrity build
5. Click on `Convert` and then on `Load this build`

Notes:

- The addon takes the player who recorded the log.
- Power or condition is detected by the damage in the log. Select it under `Damage` if the result is wrong.
- The builds are saved in `GW2/addons/GW2RotaHelper/bench/custom` and are kept when the benchmarks are updated. Delete the file there to remove a build.
- The keys of your utility skills are not part of the log.

## ⚠️ Known Limitations

Full list of issues: [here](ISSUES.md)

### ArcDPS Public API Limitations

There are a few skills that either do no direct damage to the golem or only delayed damage, which means they don't trigger through the ArcDPS combat event system. These skills appear greyed out in the rotation helper to indicate they won't advance the rotation automatically.

This limitation is inherent to the ArcDPS public API, which only forwards combat events that deal damage to enemies. Support skills, buffs, and defensive abilities don't generate these events.
The optional skill detection with the RealTime API (RTAPI) addon does not grey out these skills. A skill that RTAPI has not reported yet is skipped like with ArcDPS.  
A list of such skills can be found [here](https://github.com/franneck94/GW2_RotaHelper/blob/main/src/SkillData.cpp#L147)

NOTE: Since i have no clue about reverse engineering i cannot do the skill detection by myself. In the future i may add this if i get good, or get some help :)

## 💬 Support & Feedback

Encountered an issue or have suggestions for improvement? Reach out via Discord or submit a detailed GitHub issue.

### Benchmark File Download/Extraction Fails

1. Download the ZIP file from: https://github.com/franneck94/GW2_RotaHelper/releases/
2. Extract it in GW2/addons/
3. Open the settings.json located in GW2/addons/GW2RotaHelper with a text editor
4. Modify the entry "VersionOfLastBenchFilesUpdate" to the latest version number
