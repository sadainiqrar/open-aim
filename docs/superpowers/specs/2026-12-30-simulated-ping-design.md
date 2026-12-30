# Simulated ping

Date: 2026-12-30. Status: design approved in conversation; this spec is awaiting review.

## Goal

One rule, with no exceptions: **everything the player reacts to reaches them one full ping late.** At 60 ping, whatever is on screen or heard from the server happened 60 ms ago, so every reaction is 60 ms late.

Rounds run locally, so the player has no network latency. Holding an angle, trading and reaching cover are therefore easier than in an online match. A player can set a ping, and the round then behaves as if it were played on a server at that ping.

Success means:

- Ping 0 plays exactly as today, with identical results for the same seed and inputs.
- At ping above 0, all of these happen: hits confirm late, a peeking bot is seen late, a bot sees a peeking player late, and the player can die just after reaching cover.
- The same seed, inputs and ping always give the same result, so Watch replays still verify.

## Out of scope for the first version

- Jitter, packet loss and changing ping during a round.
- The web engine. It ignores the setting.

## Model

The simulation is the server. The player's movement, aim and gun are predicted, so they stay immediate. Everything the player learns from the server is late.

The simulation runs at 128 ticks per second.

| Value | Formula | Example |
|---|---|---|
| Player delay `D` | `round(ping * 0.128)` ticks | 60 ms: 8 ticks (62.5 ms) |
| Bot delay `B` | `round(35 * 0.128)` ticks | 35 ms: 4 ticks (31 ms) |

Delays are accurate to within half a tick (4 ms). No interpolation delay is added, so the ping set is the ping played. When ping is 0, both delays are 0 and none of the rules below apply.

The full round trip is one delay because the simulation applies player input on the tick it is made. The one-way trip out and the one-way trip back therefore add up on the return side.

### Rules when ping is above 0

1. **View.** Everything the player did not cause is presented as it was `D` ticks ago: bots, their gunfire and sounds, flashes, smokes, rockets, satchels, blasts, wave changes, hold-dot cues and duel covers. This applies in every drill type, including Iso duel and Counter Raze Ult.
2. **Player shots.** A shot at tick `t` is tested against bot poses from tick `t - D`, which is what was on screen. Damage applies to the live bot, matched by id and `bornTick`. A bot that has not been presented yet cannot be hit. A bot that is already dead takes no damage, and the shot counts as a miss. Bot utility that can be shot, such as a Reyna eye, follows the same rule.
3. **Confirmation.** Hits, kills, melee hits, enemy shots, blinds, health and armor are presented `D` ticks after they happen.
4. **Local effects of server events.** Refill on kill, on-kill ability effects and the slow from being hit apply when they are presented, not before.
5. **Bot perception.** Bot sight, aim and line of fire use the player's eye position from `B` ticks ago. Spawn triggers and other scene rules use the current position.
6. **Bot hits.** The wall check for a bot's shot also uses the position from `B` ticks ago. This is what allows a death just after reaching cover.
7. **Player death.** Once health reaches 0, the player's shots no longer do damage and are not counted. The round ends `D` ticks later, when the death is presented.
8. **Clearing a drill.** The round ends when the last kill is presented. The recorded time and score are those of the tick on which it was cleared.
9. **Time running out.** The round ends at once. Anything not yet presented still counts in the result.
10. **Utility against the player.** The server decides a blind, blast or rocket hit when it happens, using where the player is and looks at that tick. The player saw it coming `D` ticks late, so there is that much less time to turn away, dodge or press an ability.
11. **The player's own abilities** start at once, like movement and the gun. Their effect on bots is presented late.
12. **Forgiving rules.** Lethal grace (0.15 s) and post-kill grace (1 s) are off. Move-dodge stays, because it models bot accuracy rather than latency.

## Components

### `engine/sim`: delay history

A new internal unit, `net_delay.hpp`, with no dependency on drills:

- Converts a ping to ticks.
- Holds a fixed-size history of values by tick, and returns the value from `n` ticks ago. Before enough history exists, it returns the oldest value.

It can be tested alone.

### `engine/sim`: `DrillRound`

- Reads `rules.extras.netPing` when the round is created. The value is a number of milliseconds, clamped to 0 to 150. Missing or invalid values mean 0.
- Keeps two histories: the player's eye position, and what is presented (bots, bot utility, mode state, hits, enemy shots, sounds, health, armor, kill count).
- The existing accessors (`bots()`, `hits()`, `melee_hits()`, `enemy_shots()`, `bot_sounds()`, `health()`, `armor()`, `flashes()`, `flash_throws()`, `blind()`, `nearsight()`, `copycat_rockets()`, `copycat_smokes()`, `copycat_booms()`, `intercept_satchels()`, `raze_intercept()`, `raze_intercept_fx()`, `iso_duel()`, `hold_dot()`, `wave_state()`, `hidden_block_ranges()`) return the presented values, so most client code needs no change.
- `make_targets()` takes its poses from history. This extends the existing `presented-hit-v1` code, which already does this for one tick.
- Simulation code keeps using live state directly and never reads the presented values.

### `apps/client`

Drawing, audio, hit markers and the damage report already use the accessors above. Three things need checking and may need changes:

- Code that reads `result().kills` for feedback must use the presented kill count.
- Code that computes an age from `bornTick`, such as spawn effects, flashes and smokes. With delayed state, the age must be measured from the delayed tick.
- Any path that reads bot-made state another way, such as ability events or scene smokes. No server event may reach the player early.

### `app/`

- `ping-setting.js`: a "Simulated ping" slider, 0 to 150 ms in steps of 5, default 0. It follows the pattern of `scope-zoom-setting.js` and is saved as localStorage `aim-net-ping-v1`. Its hint says it needs the native engine and that scores are not sent to leaderboards.
- `native-round.js`: when loading a round, sets `doc.rules.netPing` from the setting, or removes it when the setting is 0. A published drill therefore cannot set a player's ping. It keeps the value used for the round.
- `main.js`: injects the setting script. `aim:workshop:submitScore` refuses a native round played with ping above 0, with the reason "simulated ping was on". It checks the ping the round was loaded with, not the current setting.

A setting change applies from the next round that loads.

## Replays

A recorded run stores the drill document, so `netPing` is saved with it. Watch uses the recorded document, not the viewer's setting. Runs recorded before this feature have no `netPing` and play as before, so the replay rules version does not change.

Local history and personal bests do not separate rounds by ping in this version.

## Errors

- Invalid saved setting: treated as 0.
- Invalid `netPing` in a document: treated as 0. The round still loads.

## Tests

Simulation tests in `apps/tests/sim_drill_ping_tests.cpp`, using the existing drill fixture:

1. Ping conversion, clamping and invalid values.
2. History returns the right tick, including before it is full.
3. With `netPing` missing or 0, a seeded round gives results identical to one without the feature.
4. A hit is presented exactly `D` ticks after the shot.
5. Against a moving bot, a shot at the presented position hits, and a shot at the live position misses.
6. A bot shoots `B` ticks later at a player who steps into view than it does at ping 0.
7. A player who has just reached cover can still be hit, and cannot be at ping 0.
8. A shot fired after the player died on the server, but before it was presented, does no damage.
9. The round ends `D` ticks after a lethal hit or a clearing kill.
10. Refill on kill happens when the kill is presented.
11. Two runs with the same seed, inputs and ping give the same result.
12. A flash throw is presented `D` ticks late, and the blind is decided at the real pop. A turn that would dodge it at ping 0 fails when it is started `D` ticks later.
13. In Iso duel and Counter Raze Ult, bots, covers, rockets and results are presented `D` ticks late.
14. For every presented accessor, the value at tick `t` equals the live value at `t - D`. This guards against anything leaking early.

The existing simulation tests and golden traces must pass unchanged.

App checks: the setting is saved and clamped, the loaded document carries it, and a leaderboard score is refused with ping on.

A playtest at 0, 35, 80 and 150 ms is needed to judge feel. It needs the native engine's map and skin files, which are not in the repository.
