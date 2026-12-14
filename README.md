# DungeonEscape

A C++17 dungeon game built with SFML 3.1.0 and CMake. CMake downloads SFML with FetchContent when the project is configured.

## Requirements

- CMake 3.28 or newer
- Git
- A C++17 compiler (MSVC x64 on Windows)
- VS Code with the CMake Tools extension, or another CMake-capable IDE

## Configure and build

Run these commands from the project folder:

```sh
cmake -B build
cmake --build build --config Debug
```

On Windows with the Visual Studio generator, run the game from `build/bin/Debug/DungeonEscape.exe`.
The build copies `Assets/` next to the executable.

## Run the Behaviour Tree tests

```sh
cmake --build build --config Debug --target BehaviourTreeTests
ctest --test-dir build -C Debug --output-on-failure
```

## Gameplay evaluation CSV

The game writes event, per-enemy summary, and per-trial summary rows to
`evaluation/logs/`. The 58-column gameplay CSV schema puts the session-scoped
`trial_id` on every row type; the numeric `trial` column is retained for
backward compatibility. A restart increments `trial` and creates a new ID in
the same session. New-format files can be distinguished from historical files
by the unique `trial_total_enemy_damage_dealt` and `per_enemy_damage_dealt`
headers; historical files may contain two columns named `enemy_damage_dealt`.
Existing historical CSVs are not rewritten. `attack_id`
links the attempt, target outcomes, and applied damage for one attack. The
`enemy` column contains the actor role; `actor_id`, `target_type`, and `target_id`
identify the individual source and target. A Player swing can produce multiple
`player_attack_hit` rows, one per enemy target, but is counted as one successful
swing. Each actual health change has a separate `damage_applied` row with the
amount removed from the target's health.

Combat event names are `player_attack_attempt`, `player_attack_hit`,
`player_attack_miss`, `attack_attempt`, `attack_hit`, `attack_miss`, and
`damage_applied`. Special events include `archer_desperation_activated`,
`archer_teleport`, `archer_teleport_no_destination`, `ogre_phase2_activated`,
`summon_activated`, `summon_completed`, `fireball_release`, `fireball_hit`,
`fireball_blocked`, and `fireball_miss`.

`player_swing_success_rate` is successful Player swings divided by Player attack
attempts. `enemy_attack_hit_rate` is enemy attacks that damaged the Player divided
by resolved enemy outcomes (`enemy_attack_hits + enemy_attack_misses`); the same
column in a per-enemy `summary` row uses that enemy's resolved outcomes. This
excludes attempts that have not reached an outcome when a trial ends or an
in-flight arrow is cleared. These rates are blank when their denominator is zero,
so pandas reads them as missing values instead of zero. Per-enemy summary rows also
include `per_enemy_damage_dealt` (damage dealt by that enemy role during the
trial) and `enemy_damage_received` (damage received by that enemy role). The
trial-wide `trial_total_enemy_damage_dealt` field reports total damage dealt by
all enemies. `player_missed_swings`
counts completed Player swings that hit no enemy. `enemy_attack_misses` includes
ordinary misses and the Goblin Caster's blocked or missed fireballs. Caster outcome
columns separately report releases, hits, world blocks, and misses.

## Assets

Assets are by Nika Studio. See [the Fantasy Dungeon asset page](https://nikastudio.itch.io/fantasy-dungeon-top-down-pixel-rpg-asset-pack-unity-6-urp), `Assets/README_IMPORT.txt`, and `Assets/LICENSE.txt` for credit and license terms.

## SFML version

The project fetches SFML 3.1.0. To change the version, update the `GIT_TAG` value in `CMakeLists.txt`.

## Project license

The SFML CMake template source files retain their original Public Domain/MIT license terms in `LICENSE.md`. The game assets have their own license in `Assets/LICENSE.txt`.
