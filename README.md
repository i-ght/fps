# fps

A skill-based arena shooter in C, with rooms that can share the same space.

The better player should win. Shots go exactly where you aim, the rules have no
randomness, and every item spawns on a match clock that everyone can see.

## Build and run

Needs gcc, pkg-config and SDL3. On Ubuntu: `sudo apt install gcc pkg-config libsdl3-dev`

```sh
./build.sh                  # debug build, catches memory bugs
./build.sh release          # fast build
./bin/fps maps/relay.map    # no map given: maps/loop.map
./clean.sh                  # delete bin/
```

A map file that doesn't exist yet starts a new map.

## Controls

| Key | |
|---|---|
| WASD, mouse | move, look |
| Right mouse | jump (hold to keep jumping) |
| Space or left mouse | fire |
| E / F | grenade / melee |
| R | reload (on timed courses: restart) |
| 1-4, Q, wheel | switch weapon |
| Left Shift or middle mouse | zoom (not the lightning gun) |
| B | bot: off, easy, normal, hard |
| G | strafe jumping guide |
| Tab | map editor |
| Backspace | new match |
| Esc | quit |

Sensitivity, field of view and volume are at the top of `src/code.c`.

## Rules

First to 15 kills. Killing yourself costs a point.

You have 100 shield and 100 health. The shield recharges after 4 seconds without
damage. Health only comes back from health packs.
You start with a pistol and 4 grenades.

| Weapon | To kill from full |
|---|---|
| Pistol | 2 body + 1 head, or 4 body |
| Sniper | 1 head or 2 body; 4 bullets, then reload |
| Lightning gun | 40 hits, 32 a second, up to 24 m |
| Rockets | 1 direct hit, even through overshield |
| Grenade | 2 close ones, if no health pack in between |
| Melee | 2 |

Your own blasts hurt you as much as anyone else.

| Spawns every | |
|---|---|
| 2 minutes | rockets |
| 1 minute | sniper, overshield, camo |
| 30 seconds | lightning gun, grenades (4 single ones; you can carry 4), health |

Maps can set their own times. It doesn't matter when an item was last taken.

## Tricks

- **Strafe jump:** hold jump and W + D while turning right, then W + A while
  turning left. Practise on `strafe.map`.
- **Skim:** if your jump will clear a ledge, hitting its face costs no speed.
- **Grenade jump:** drop one at your feet and jump just before it explodes.
- **Rocket jump:** the same with a rocket, but you need overshield to live.
- **Grenade reload:** E, then R straight away, does both at once.
- **Backpack reload:** R, R, Q quickly. The gun reloads while you use another.
- **Move items:** blasts throw them. Knock a power-up off its ledge, or send the
  rockets across the map.

## Maps

| | |
|---|---|
| `relay` | built around teleporters, with two sealed rooms |
| `cellar` | asymmetric, tower over a hall |
| `vault` | two identical halves |
| `duel` | small, for 1v1 |
| `loop` | one lap round the pillar doesn't bring you back; two do |
| `range` | shooting practice |
| `strafe` | strafe jumping course with a timer |

## Map editor

Tab switches between playing and editing. The keys are listed on screen. Ctrl+S saves.

Rooms must be convex: build an L-shape from two. A doorway is a wall that two rooms
share exactly. Rooms may overlap, and a doorway decides which one you see and enter.

Maps are text files. The format is described in `src/map.c`.

## Code

| | |
|---|---|
| `code.c` | window, input, main loop |
| `game.c` | movement and collision |
| `fight.c`, `weapon.c` | combat rules and their numbers |
| `bot.c`, `nav.c` | the bot and its pathfinding |
| `trace.c`, `geometry.c` | lines through rooms, shared maths |
| `map.c`, `map_edit.c`, `editor.c` | maps and the editor |
| `render.c`, `*_view.c`, `guide.c` | drawing |
| `race.c` | course timer |
| `sound.c` | sounds, all generated in code |

The rules run 128 times a second whatever the frame rate, and don't use SDL.
To tune the feel, change the numbers at the top of `game.c`, `fight.c` and `weapon.c`.

## Thanks

To Bisqwit, whose [portal rendering video](https://www.youtube.com/watch?v=HQYsFshbkYw)
started this. The code here is our own.
