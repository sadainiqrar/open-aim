# Simulated Ping Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let a player set a ping so everything they react to reaches them that many milliseconds late.

**Architecture:** `DrillRound::State` is the server and keeps running live. At the end of each step it captures everything the player can perceive into a history. The public accessors return the capture from `D` ticks ago, so the client draws and plays a delayed world. The ping travels in the drill document as `rules.netPing`, so recorded runs replay correctly.

**Tech Stack:** C++20 (`av_sim`, doctest, CMake, Ninja, vcpkg), Electron and plain JavaScript (`node --test`), GitHub Actions.

**Spec:** `docs/superpowers/specs/2026-12-30-simulated-ping-design.md`

---

## Files

| File | Change |
|---|---|
| `native/engine/sim/src/net_delay.hpp` | New. Ping to ticks, and a history of values |
| `native/engine/sim/src/drill_round.cpp` | Capture, delayed accessors, rewound targets, delayed confirmation, round end |
| `native/engine/sim/include/av/sim/drill_round.hpp` | `confirmed_pellets()`, `net_ticks()` |
| `native/apps/client/drill_session.{cpp,hpp}` | Blood from confirmed pellets; `fired()` |
| `native/apps/tests/sim_drill_ping_tests.cpp` | New tests |
| `native/apps/tests/CMakeLists.txt` | Add the test file |
| `app/net-ping.cjs` | New. Reads and clamps the saved setting |
| `app/ping-setting.js` | New. Settings row |
| `app/native-round.js` | Writes `rules.netPing`, remembers the ping per drill |
| `app/main.js` | Injects the row, refuses leaderboard scores |
| `scripts/test-net-ping.cjs` | New tests |

`drill_round.cpp` line numbers below are from commit `b40812e` and shift as tasks land. Find the quoted code, not the number.

## Commands

Run from `native/` in PowerShell. The first bootstrap and configure are slow because vcpkg compiles the libraries.

```powershell
./tools/bootstrap.ps1
. ./tools/devshell.ps1
cmake --preset release -DAIMVAL_HEADLESS=ON
cmake --build --preset release --target aimval_tests
./build/release/apps/tests/aimval_tests.exe --test-case="Ping*"
```

`AIMVAL_HEADLESS` builds only the simulation and its tests. The client is compiled by the installer workflow in Task 9.

---

### Task 1: Baseline

- [ ] **Step 1:** Confirm the installer run for `0ad6e98` succeeded and note any failure that exists without the ping code.
- [ ] **Step 2:** Run the commands above without the filter: `./build/release/apps/tests/aimval_tests.exe`. Save the output. Tests that need map files fail unless `app/site/aim-maps/*.collision.json` is present; add them with `git sparse-checkout add` from PowerShell (Git Bash rewrites leading slashes) and set `AIMVAL_UPSTREAM` to the repository root.

Expected: a recorded list of passing and failing tests to compare with later.

### Task 2: Delay unit

**Files:** Create `native/engine/sim/src/net_delay.hpp`, `native/apps/tests/sim_drill_ping_tests.cpp`; modify `native/apps/tests/CMakeLists.txt`.

- [ ] **Step 1: Write the failing test**

Add `sim_drill_ping_tests.cpp` after `sim_drill_move_dodge_tests.cpp` in `CMakeLists.txt`.

```cpp
#include "net_delay.hpp"
#include "sim_drill_fixture.hpp"

#include <algorithm>
#include <cmath>
#include <doctest/doctest.h>

using namespace av::sim;

TEST_CASE("Ping converts to ticks")
{
    CHECK(net::ping_ticks(0) == 0);
    CHECK(net::ping_ticks(5) == 1);
    CHECK(net::ping_ticks(35) == 4);
    CHECK(net::ping_ticks(60) == 8);
    CHECK(net::ping_ticks(150) == 19);
}

TEST_CASE("Ping is read from drill rules and clamped")
{
    using nlohmann::json;
    CHECK(net::ping_from(json::object()) == 0);
    CHECK(net::ping_from(json{{"netPing", 60}}) == 60);
    CHECK(net::ping_from(json{{"netPing", 900}}) == 150);
    CHECK(net::ping_from(json{{"netPing", -5}}) == 0);
    CHECK(net::ping_from(json{{"netPing", "60"}}) == 0);
    CHECK(net::ping_from(json{{"netPing", nullptr}}) == 0);
}

TEST_CASE("Ping history returns older values")
{
    net::History<int> history(3);
    history.push(10);
    CHECK(history.ago(3) == 10); // Not full yet: the oldest value.
    history.push(11);
    history.push(12);
    history.push(13);
    CHECK(history.ago(0) == 13);
    CHECK(history.ago(3) == 10);
    history.push(14);
    CHECK(history.ago(3) == 11);
}
```

- [ ] **Step 2:** Build. Expected: FAIL, `net_delay.hpp` not found.

- [ ] **Step 3: Implement**

```cpp
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <nlohmann/json.hpp>
#include <utility>

// Simulated ping: the round is the server and the player perceives it late.
namespace av::sim::net {

inline constexpr double max_ping_ms = 150;
inline constexpr double bot_ping_ms = 35;

[[nodiscard]] inline int ping_ticks(double ms)
{
    return ms > 0 ? std::max(1, static_cast<int>(std::lround(ms * 0.128))) : 0;
}

[[nodiscard]] inline double ping_from(const nlohmann::json& rules)
{
    const auto it = rules.find("netPing");
    if (it == rules.end() || !it->is_number()) return 0;
    const double ms = it->get<double>();
    return std::isfinite(ms) ? std::clamp(ms, 0.0, max_ping_ms) : 0;
}

template <class T>
class History {
public:
    explicit History(std::size_t depth = 0) : depth_(depth) {}

    void push(T value)
    {
        values_.push_front(std::move(value));
        if (values_.size() > depth_ + 1) values_.pop_back();
    }

    // The value pushed n pushes before the newest, or the oldest one kept.
    [[nodiscard]] const T& ago(std::size_t n) const
    {
        return values_[std::min(n, values_.size() - 1)];
    }

private:
    std::size_t depth_;
    std::deque<T> values_;
};

}
```

- [ ] **Step 4:** Build and run `--test-case="Ping*"`. Expected: 3 passed.
- [ ] **Step 5:** Commit: `Add simulated ping delay unit`.

### Task 3: Present the world late

**Files:** Modify `drill_round.cpp`, `drill_round.hpp`; test `sim_drill_ping_tests.cpp`.

- [ ] **Step 1: Write the failing tests**

```cpp
namespace {

DrillFile ping_drill(double ping)
{
    DrillFile file;
    auto& rules = file.doc.rules;
    rules.duration = 20;
    rules.weapon = "vandal";
    rules.fireMode = "single";
    rules.scoring = "clicking";
    rules.playerMovable = true;
    if (ping > 0) rules.extras["netPing"] = ping;
    file.doc.playerSpawn.position = {0, 0, 0};
    SceneBlock floor;
    floor.id = "floor";
    floor.position = {0, -0.5, 0};
    floor.size = {80, 1, 80};
    floor.color = "#888888";
    floor.collidable = true;
    file.doc.blocks.push_back(floor);
    SceneActor actor;
    actor.id = "bot";
    actor.body.shape = BodyShape::humanoid;
    actor.body.headSize = 1;
    file.doc.actors.push_back(actor);
    SceneSpawner node;
    node.id = "spawn";
    node.actorTemplateId = "bot";
    node.kind = SpawnerKind::fixed;
    node.maxAlive = 1;
    node.position = ScenePoint{0, 0, -10};
    node.spawnDelay = {0, 0};
    file.doc.spawners.push_back(node);
    return file;
}

struct PingRound {
    test::DrillResources resources;
    test::DrillWorld world;
    DrillRound round;

    explicit PingRound(const DrillFile& file)
        : world(test::drill_world(file.doc, resources.movement.capsule().walkableNormal)),
          round(file, test::rules, resources.bodies, resources.movement, resources.weapons,
                world.collision, world.projectiles, {.seed = 42})
    {
    }

    // Looks at the head of the first live bot as presented.
    void aim(DrillInput& input) const
    {
        for (const auto& bot : round.bots()) {
            if (!bot.alive) continue;
            const Vec3 d = bot.position + bot.offset + Vec3{0, 1.6, 0} - round.pose().eye;
            input.movement.view.yaw = std::atan2(-d.x, -d.z);
            input.movement.view.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
        }
    }
};

}

TEST_CASE("Ping presents bots late")
{
    PingRound live(ping_drill(0)), late(ping_drill(60));
    int liveTick = -1, lateTick = -1;
    for (int tick = 1; tick <= 200; ++tick) {
        live.round.step({});
        late.round.step({});
        if (liveTick < 0 && !live.round.bots().empty()) liveTick = tick;
        if (lateTick < 0 && !late.round.bots().empty()) lateTick = tick;
    }
    REQUIRE(liveTick > 0);
    CHECK(late.round.net_ticks() == 8);
    CHECK(lateTick - liveTick == 8);
}
```

- [ ] **Step 2:** Build. Expected: FAIL, no member `net_ticks`.

- [ ] **Step 3: Add state.** Include `net_delay.hpp`. In `DrillRound::State`, after `std::vector<DrillBot> views;`:

```cpp
    // net-ping-v1: this state is the server. `present()` captures what the player can perceive
    // after each step; the accessors return the capture from netTicks ago.
    struct Presented {
        std::vector<DrillBot> bots;
        std::vector<DrillSpawn> spawns;
        std::vector<DrillEnemyShot> enemyShots;
        std::vector<DrillHit> hits;
        std::vector<DrillMeleeHit> meleeHits;
        std::vector<PelletResult> pellets;
        std::vector<DrillBotSound> sounds;
        std::vector<DrillFlash> flashes;
        std::vector<DrillFlashThrow> flashThrows;
        DrillBlind blind;
        bool nearsight = false;
        double health = 0, armor = 0;
        DrillResult result;
        std::optional<DrillWaves> waves;
        std::optional<DrillHoldDot> holdDot;
        std::optional<DrillIsoDuel> isoDuel;
        std::optional<DrillRazeIntercept> raze;
        std::optional<DrillRound::TrackOn> trackOn;
        DrillRazeFx razeFx;
        std::vector<Vec3> rockets, satchels;
        std::vector<std::pair<Vec3, std::int64_t>> booms;
        std::vector<std::pair<std::size_t, std::size_t>> hidden, hiddenProjectile;
    };
    struct PlayerSample { Vec3 eye{}, feet{}; double yaw = 0, pitch = 0; };
    int netTicks = 0, botTicks = 0;
    net::History<Presented> presentation;
    net::History<PlayerSample> playerHistory;
    DrillResult shownResult;
    std::vector<PelletResult> localPellets;
    std::uint64_t localShots = 0;

    const Presented& shown() const { return presentation.ago(static_cast<std::size_t>(netTicks)); }

    // The bot as it was on the player's screen, or null when it was not there.
    const DrillBot* target_view(const Bot& bot) const
    {
        if (!netTicks) return &bot.view;
        const auto& bots = shown().bots;
        const auto it = std::ranges::find_if(bots, [&](const DrillBot& b) {
            return b.id == bot.view.id && b.bornTick == bot.view.bornTick && b.alive && b.visible;
        });
        return it == bots.end() ? nullptr : &*it;
    }
```

- [ ] **Step 4: Move the computed accessors into State.** Move the bodies of `wave_state`, `hold_dot`, `raze_intercept`, `copycat_rockets`, `copycat_booms`, `intercept_satchels`, `iso_duel`, `hidden_block_ranges`, `hidden_projectile_block_ranges` and `raze_intercept_fx` into `State` as `const` methods with the same names, replacing `state_->` with nothing (`state_->result.time` becomes `this->result.time` in `wave_state`, where a local is also called `result`). `HoldDotState` no longer needs the `State::` prefix.

- [ ] **Step 5: Capture.** Add to `State`:

```cpp
    void present()
    {
        if (!netTicks) return;
        const double late = netTicks * tick_seconds;
        Presented p;
        p.bots = views;
        p.spawns = spawns;
        p.enemyShots = enemyShots;
        p.hits = hits;
        p.meleeHits = meleeHits;
        p.pellets = resolved.pellets;
        p.sounds = botSounds;
        p.flashes = flashes;
        p.flashThrows = flashThrows;
        // Absolute times move with the delay, so ages match what the player sees.
        for (auto& f : p.flashThrows) {
            f.thrownAt += late;
            f.detonateAt += late;
            f.teleAt += late;
            f.endAt += late;
            if (f.brokenAt >= 0) f.brokenAt += late;
        }
        p.blind = blind;
        if (p.blind.until >= 0) {
            p.blind.from += late;
            p.blind.until += late;
        }
        p.nearsight = nearsight;
        p.health = health;
        p.armor = armor;
        p.result = result;
        p.waves = wave_state();
        p.holdDot = hold_dot();
        p.isoDuel = iso_duel();
        p.raze = raze_intercept();
        p.trackOn = trackOn;
        p.razeFx = raze_intercept_fx();
        for (auto& boom : p.razeFx.satchelBooms) boom.tick += netTicks;
        if (p.razeFx.rocket) p.razeFx.rocket->born += netTicks;
        if (p.razeFx.rocketBoom) p.razeFx.rocketBoom->tick += netTicks;
        p.rockets = copycat_rockets();
        p.satchels = intercept_satchels();
        p.booms = copycat_booms();
        for (auto& [position, at] : p.booms) at += netTicks;
        p.hidden = hidden_block_ranges();
        p.hiddenProjectile = hidden_projectile_block_ranges();
        presentation.push(std::move(p));

        // Clock, shots and falls are the player's own; the rest of the score is news.
        shownResult = shown().result;
        shownResult.time = result.time;
        shownResult.shots = localShots;
        shownResult.fell = result.fell;
        shownResult.complete = false;
        // Impacts stay, but not whom they hit.
        localPellets = resolved.pellets;
        for (auto& pellet : localPellets) {
            if (pellet.first) { pellet.first->actor.reset(); pellet.first->zone.reset(); }
            for (auto& hit : pellet.additional) { hit.actor.reset(); hit.zone.reset(); }
        }
    }
```

At the end of the constructor, after `health = tuning.health;`:

```cpp
        netTicks = net::ping_ticks(net::ping_from(drill.doc.rules.extras));
        botTicks = netTicks ? net::ping_ticks(net::bot_ping_ms) : 0;
        presentation = net::History<Presented>(static_cast<std::size_t>(netTicks));
        playerHistory = net::History<PlayerSample>(static_cast<std::size_t>(botTicks));
        present();
```

Call `present();` as the last statement of `State::step`. In `player_shot`, add `++localShots;` next to `++result.shots;`.

- [ ] **Step 6: Accessors.** Each returns the delayed value when ping is on:

```cpp
const DrillResult& DrillRound::result() const
{
    return state_->netTicks && !state_->result.complete ? state_->shownResult : state_->result;
}
int DrillRound::net_ticks() const { return state_->netTicks; }
std::span<const DrillBot> DrillRound::bots() const { return state_->netTicks ? state_->shown().bots : state_->views; }
std::span<const DrillSpawn> DrillRound::spawns() const { return state_->netTicks ? state_->shown().spawns : state_->spawns; }
std::span<const DrillEnemyShot> DrillRound::enemy_shots() const { return state_->netTicks ? state_->shown().enemyShots : state_->enemyShots; }
std::span<const DrillHit> DrillRound::hits() const { return state_->netTicks ? state_->shown().hits : state_->hits; }
std::span<const DrillMeleeHit> DrillRound::melee_hits() const { return state_->netTicks ? state_->shown().meleeHits : state_->meleeHits; }
std::span<const DrillBotSound> DrillRound::bot_sounds() const { return state_->netTicks ? state_->shown().sounds : state_->botSounds; }
std::span<const DrillFlash> DrillRound::flashes() const { return state_->netTicks ? state_->shown().flashes : state_->flashes; }
std::span<const DrillFlashThrow> DrillRound::flash_throws() const { return state_->netTicks ? state_->shown().flashThrows : state_->flashThrows; }
const DrillBlind& DrillRound::blind() const { return state_->netTicks ? state_->shown().blind : state_->blind; }
bool DrillRound::nearsight() const { return state_->netTicks ? state_->shown().nearsight : state_->nearsight; }
double DrillRound::health() const { return state_->netTicks ? state_->shown().health : state_->health; }
std::optional<double> DrillRound::armor() const
{
    if (state_->armorMax <= 0) return std::nullopt;
    return state_->netTicks ? state_->shown().armor : state_->armor;
}
std::span<const PelletResult> DrillRound::pellets() const { return state_->netTicks ? state_->localPellets : state_->resolved.pellets; }
std::span<const PelletResult> DrillRound::confirmed_pellets() const
{
    if (!state_->netTicks) return {};
    return state_->shown().pellets;
}
std::optional<DrillRound::TrackOn> DrillRound::track_on() const { return state_->netTicks ? state_->shown().trackOn : state_->trackOn; }
std::optional<DrillWaves> DrillRound::wave_state() const { return state_->netTicks ? state_->shown().waves : state_->wave_state(); }
std::optional<DrillHoldDot> DrillRound::hold_dot() const { return state_->netTicks ? state_->shown().holdDot : state_->hold_dot(); }
std::optional<DrillIsoDuel> DrillRound::iso_duel() const { return state_->netTicks ? state_->shown().isoDuel : state_->iso_duel(); }
std::optional<DrillRazeIntercept> DrillRound::raze_intercept() const { return state_->netTicks ? state_->shown().raze : state_->raze_intercept(); }
DrillRazeFx DrillRound::raze_intercept_fx() const { return state_->netTicks ? state_->shown().razeFx : state_->raze_intercept_fx(); }
std::vector<Vec3> DrillRound::copycat_rockets() const { return state_->netTicks ? state_->shown().rockets : state_->copycat_rockets(); }
std::vector<Vec3> DrillRound::intercept_satchels() const { return state_->netTicks ? state_->shown().satchels : state_->intercept_satchels(); }
std::vector<std::pair<Vec3, std::int64_t>> DrillRound::copycat_booms() const { return state_->netTicks ? state_->shown().booms : state_->copycat_booms(); }
std::vector<std::pair<std::size_t, std::size_t>> DrillRound::hidden_block_ranges() const { return state_->netTicks ? state_->shown().hidden : state_->hidden_block_ranges(); }
std::vector<std::pair<std::size_t, std::size_t>> DrillRound::hidden_projectile_block_ranges() const { return state_->netTicks ? state_->shown().hiddenProjectile : state_->hidden_projectile_block_ranges(); }
```

Declare in `drill_round.hpp`, next to `pellets()`:

```cpp
    // net-ping-v1: with simulated ping, what the server confirmed about the player's shots
    // net_ticks() ago. Empty at ping 0, where pellets() already carries the hits.
    [[nodiscard]] std::span<const PelletResult> confirmed_pellets() const;
    [[nodiscard]] int net_ticks() const;
```

- [ ] **Step 7:** Build and run `--test-case="Ping*"`, then the full suite. Expected: ping tests pass and the full suite matches Task 1.
- [ ] **Step 8:** Commit: `Present drill rounds late with simulated ping`.

### Task 4: Shots hit what was on screen

- [ ] **Step 1: Write the failing test**

```cpp
TEST_CASE("Ping confirms a hit late and at the presented position")
{
    auto file = ping_drill(60);
    StrafeBehavior strafe;
    strafe.speed = {5.4, 5.4};
    strafe.travel = {6, 6};
    file.doc.actors[0].behaviors.push_back({BehaviorKind::strafe, strafe});
    PingRound game(file);
    DrillInput input;
    for (int i = 0; i < 100; ++i) game.round.step(input);
    game.aim(input);
    input.fire = true;
    game.round.step(input);
    input.fire = false;
    REQUIRE(game.round.result().shots == 1);
    CHECK(game.round.hits().empty());
    int waited = 0;
    while (game.round.hits().empty() && waited < 40) {
        game.round.step(input);
        ++waited;
    }
    CHECK(waited == 8);
    CHECK(game.round.result().hits == 1);
}
```

- [ ] **Step 2:** Run. Expected: FAIL. The bot has moved on, so the shot misses.

- [ ] **Step 3: Implement.** In `make_targets`, after `targets.clear();`:

```cpp
        if (netTicks) {
            for (std::size_t i = 0; i < actors.size(); ++i) {
                const auto& live = actors[i].view;
                const auto* seen = target_view(actors[i]);
                if (!live.alive || !live.visible || !seen || seen->ccDismiss) continue;
                targets.push_back({live.id, bodies.place(*seen->body, bot_pose(*seen), shapes[i]),
                                   seen->body->shape == BodyShape::humanoid});
            }
            return;
        }
```

In `melee_step`, replace `const auto& v = bot.view;` in the search loop with:

```cpp
                const auto* seen = target_view(bot);
                if (!seen || !bot.view.alive) continue;
                const auto& v = *seen;
```

In `reyna_eye_shot`, test the window at the time on screen, and keep `now` for `brokenAt`:

```cpp
            const double seenAt = now - netTicks * tick_seconds;
            if (seenAt < c.detonateAt || seenAt >= c.endAt) continue;
```

The player also bumps into, and sets traps for, the bots they can see. In the `blockers` loop use `const auto* seen = target_view(actor); if (!seen || !actor.view.alive) continue; const auto& bot = *seen;`. In the `cypherBots` loop add the same null check, and take position, offset and scale from `*seen`.

- [ ] **Step 4:** Run the ping tests and the full suite. Expected: PASS, no change from Task 1.
- [ ] **Step 5:** Commit: `Test shots against bots as presented`.

### Task 5: Bots see the player late

- [ ] **Step 1: Write the failing tests**

```cpp
namespace {

DrillFile cover_drill(double ping)
{
    auto file = ping_drill(ping);
    file.doc.rules.extras["lethalGrace"] = false;
    ShooterBehavior shooter;
    shooter.difficulty = "hard";
    shooter.reaction = {0.1, 0.1};
    shooter.aimErrorDeg = 0;
    shooter.maxRangeM = 60;
    file.doc.actors[0].behaviors.push_back({BehaviorKind::shooter, shooter});
    SceneBlock wall;
    wall.id = "wall";
    wall.position = {-6, 2, -5};
    wall.size = {10, 4, 1};
    wall.color = "#888888";
    wall.collidable = true;
    file.doc.blocks.push_back(wall);
    return file;
}

// Ticks until the bot first fires at a player who steps out from behind the wall.
int first_shot(double ping)
{
    auto file = cover_drill(ping);
    file.doc.playerSpawn.position = {-4, 0, 0};
    PingRound game(file);
    DrillInput input;
    for (int i = 0; i < 128; ++i) game.round.step(input);
    input.movement.strafe = 1;
    for (int i = 1; i <= 256; ++i) {
        game.round.step(input);
        if (!game.round.enemy_shots().empty()) return i - game.round.net_ticks();
    }
    return -1;
}

}

TEST_CASE("Ping delays when a bot sees the player peek")
{
    const int live = first_shot(0), late = first_shot(60);
    REQUIRE(live > 0);
    CHECK(late - live == net::ping_ticks(net::bot_ping_ms));
}
```

- [ ] **Step 2:** Run. Expected: FAIL with a difference of 0.

- [ ] **Step 3: Implement.** After `frame.bodies = &bodies;` in `step`:

```cpp
        playerHistory.push({eye, player.position, player.view.yaw, player.view.pitch});
```

Before the `update_bot` loop, build the bots' view of the player and use it for the loop:

```cpp
        const auto& seenPlayer = playerHistory.ago(static_cast<std::size_t>(botTicks));
        Frame botFrame{frame.tick, frame.elapsed, seenPlayer.eye, tuning, collision, projectiles,
                       botGround, weapons, frame.actors, hasSmokes, propSmokes, &mirrorHistory,
                       seenPlayer.yaw, &hunterState};
        botFrame.faceAlways = frame.faceAlways;
        botFrame.playerPitch = seenPlayer.pitch;
        botFrame.bodies = &bodies;
        for (auto& bot : actors) {
            update_bot(bot, botFrame);
        }
```

With ping 0 `botTicks` is 0, so `botFrame` equals `frame`. Change `apply_enemy_shots(Vec3 eye)` to `apply_enemy_shots(Vec3 eye, Vec3 feet)`, use `feet.y` instead of `player.position.y` in the `target.y` line, and call `apply_enemy_shots(seenPlayer.eye, seenPlayer.feet);`.

Turn the forgiving rules off:

```cpp
        const bool lethalGraceOn = !netTicks
            && !(lethalGrace.is_boolean() && !lethalGrace.get<bool>());
```

- [ ] **Step 4: Add the cover test**

```cpp
TEST_CASE("Ping lets a shot land just after the player reaches cover")
{
    // The tick after line of sight ends, by ping: was the player still hit?
    const auto hit_behind_cover = [](double ping) {
        for (int start = 0; start < 40; ++start) {
            auto file = cover_drill(ping);
            file.doc.playerSpawn.position = {1, 0, 0};
            file.doc.rules.extras["startArmor"] = "none";
            PingRound game(file);
            DrillInput input;
            for (int i = 0; i < start; ++i) game.round.step(input);
            input.movement.strafe = -1;
            for (int i = 0; i < 256 && !game.round.result().complete; ++i) {
                const auto eye = game.round.pose().eye;
                const bool covered = !game.world.projectiles.sight_clear(eye, {0, 1.6, -10});
                game.round.step(input);
                for (const auto& shot : game.round.enemy_shots()) {
                    if (covered && shot.hit && !game.round.net_ticks()) return true;
                    if (shot.hit && game.round.net_ticks() && covered) return true;
                }
            }
        }
        return false;
    };
    CHECK_FALSE(hit_behind_cover(0));
    CHECK(hit_behind_cover(60));
}
```

- [ ] **Step 5:** Run the ping tests and the full suite. Expected: PASS.
- [ ] **Step 6:** Commit: `Let bots see the player late`.

### Task 6: Late rewards, tagging and round end

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("Ping ends a cleared round when the kill is presented")
{
    auto file = ping_drill(60);
    CrossBehavior stay; // Counts as spent when killed, so one kill clears the drill.
    stay.waypoints = {{0, 0, -10}, {0, 0, -10}};
    stay.speed = 5;
    stay.interval = {0, 0};
    stay.respawn = false;
    file.doc.actors[0].behaviors.push_back({BehaviorKind::cross, stay});
    file.doc.actors[0].health = 1;
    PingRound game(file);
    DrillInput input;
    for (int i = 0; i < 64; ++i) game.round.step(input);
    game.aim(input);
    input.fire = true;
    game.round.step(input);
    input.fire = false;
    int waited = 0;
    while (!game.round.result().complete && waited < 40) {
        CHECK(game.round.result().kills == 0);
        game.round.step(input);
        ++waited;
    }
    CHECK(waited == 8);
    CHECK(game.round.result().kills == 1);
    CHECK(game.round.result().endReason == "cleared");
}

TEST_CASE("Ping ends a lost round when the death is presented and ignores later shots")
{
    auto file = cover_drill(60);
    file.doc.playerSpawn.position = {1, 0, 0};
    file.doc.rules.playerDeath = "endRound";
    PingRound game(file);
    DrillInput input;
    input.fire = true;
    std::uint64_t shown = 0;
    for (int i = 0; i < 2000 && !game.round.result().complete; ++i) {
        game.round.step(input);
        input.fire = !input.fire;
        if (!game.round.result().complete) {
            CHECK_FALSE(game.round.result().playerDied);
            shown = game.round.result().shots;
        }
    }
    CHECK(game.round.result().playerDied);
    CHECK(game.round.health() <= 0);
    CHECK(game.round.result().shots < shown); // Fired after the server's kill: not counted.
}

TEST_CASE("Ping rounds repeat exactly")
{
    const auto play = [] {
        auto file = cover_drill(60);
        file.doc.playerSpawn.position = {1, 0, 0};
        PingRound game(file);
        DrillInput input;
        for (int i = 0; i < 1000 && !game.round.result().complete; ++i) {
            input.fire = i % 20 == 0;
            input.movement.strafe = i / 40 % 2 ? 1 : -1;
            game.round.step(input);
        }
        const auto& r = game.round.result();
        return std::tuple{r.score, r.kills, r.hits, r.shots, r.damageTaken, game.round.tick()};
    };
    CHECK(play() == play());
}
```

Add `#include <tuple>` to the test file.

- [ ] **Step 2:** Run. Expected: the two round-end tests FAIL.

- [ ] **Step 3: Round end.** Add to `State`:

```cpp
    // net-ping-v1: the server's round is over but the player has not seen it yet.
    std::int64_t endAt = -1;
    bool playerDown = false;
    DrillResult endResult;
    bool ending() const { return endAt >= 0; }

    void player_killed()
    {
        if (netTicks) playerDown = true;
        else result.playerDied = result.complete = true;
    }
```

Use `player_killed()` in `record_enemy_shot` and in `deal_player` instead of setting the two flags. Falls keep ending the round at once, because they are the player's own movement.

- `take_damage`: return `0.0` first when `ending() || (netTicks && playerDown)`.
- `player_shot`: after `++localShots`, when `ending() || playerDown`, resolve against no targets and return before anything is counted:

```cpp
        ++localShots;
        if (ending() || playerDown) {
            resolved = resolve_weapon_shot(projectiles, weapons, *weapon, shot, {});
            return;
        }
        ++result.shots;
```

- `killed`: when `ending()`, only set `bot.view.alive = false` and return.
- `record_tick`: return first when `ending()`.

Replace `result.complete |= frame.elapsed - pausedSeconds >= scene.duration || cleared;` and the block after it with:

```cpp
        const bool timeUp = frame.elapsed - pausedSeconds >= scene.duration;
        const bool wasEnding = ending();
        if (!wasEnding) {
            if (netTicks && !result.complete && !timeUp && (cleared || playerDown)) {
                endAt = tick + netTicks;
                result.playerDied = playerDown;
            } else {
                result.playerDied |= playerDown;
                result.complete |= timeUp || cleared || playerDown;
            }
        }
        if (!wasEnding && (result.complete || ending())) {
            result.endReason = cleared ? "cleared" : result.playerDied ? "died" : "time";
            if (drill.doc.rules.moment) {
                result.stars = moment_stars(drill.doc.rules.moment->parSeconds, result);
            }
        }
```

Keep the score code as it is. Replace the `recorder.finish` block with:

```cpp
        if (!wasEnding && (result.complete || ending())) {
            recorder.finish(record_input(eye, shot.has_value()));
            endResult = result;
        } else if (wasEnding) {
            result = endResult;
            result.complete = tick >= endAt;
        }
```

`moment_stars` and `recorder.finish` may read `result.complete`; pass a copy with it set if they do.

- [ ] **Step 4: Late rewards and tagging.** Add a queue of actions, run at the start of each step after `abilityEvents` is cleared:

```cpp
    struct Late { std::int64_t at; std::function<void()> run; };
    std::vector<Late> lateActions;

    // Runs now at ping 0, else when the player learns of it.
    void when_presented(std::function<void()> action)
    {
        if (!netTicks) action();
        else lateActions.push_back({tick + netTicks, std::move(action)});
    }

    void run_late_actions()
    {
        auto due = std::exchange(lateActions, {});
        for (auto& entry : due) {
            if (entry.at <= tick) entry.run();
            else lateActions.push_back(std::move(entry));
        }
    }
```

Wrap these, capturing values and never references to bots:

- `killed`: the `reyna_on_kill` call. Read `tick` inside the action.
- `player_shot`: `refill_weapon_on_kill`, only when `weapon` is still the same definition.
- `apply_enemy_shots`: `movement.hit_slow`, with its type and stance computed at the hit.
- `step`: `ability_on_kill` and the Blade Storm refill event. Leave the `else if` branch that syncs `ability.blades` unchanged.
- `step`: Iso orbs. With ping on, push the kill target to a `lateIsoKills` vector through `when_presented`, and pass that vector to `iso_after_tick`, then clear it.
- `take_damage`, Iso shield: the server spends the shield at once and the player sees it break later:

```cpp
        if (ability.enabled && ability.agent == AgentId::iso && ability.isoShield && raw > 0
            && !isoShieldSpent) {
            isoShieldSpent = netTicks > 0;
            when_presented([this, raw] {
                isoShieldSpent = false;
                if (iso_absorb(ability, tick, raw)) {
                    abilityEvents.push_back({AbilityEventType::end, AbilitySlot::e, 0,
                                             "isoShieldBreak"});
                }
            });
            return 0.0;
        }
```

- [ ] **Step 5: Test tagging and utility**

```cpp
TEST_CASE("Ping shows damage and its slow together")
{
    auto file = cover_drill(60);
    file.doc.playerSpawn.position = {1, 0, 0};
    PingRound game(file);
    const double full = game.round.health();
    int hurt = -1, slowed = -1;
    for (int i = 0; i < 1000 && (hurt < 0 || slowed < 0); ++i) {
        game.round.step({});
        if (hurt < 0 && game.round.health() < full) hurt = i;
        if (slowed < 0 && game.round.player().hitSlowType >= 0) slowed = i;
    }
    REQUIRE(hurt > 0);
    CHECK(std::abs(slowed - hurt) <= 1);
}
```

```cpp
TEST_CASE("Ping presents flashes and hold dots late")
{
    const auto run = [](double ping) {
        auto file = ping_drill(ping);
        file.doc.rules.extras["holdDot"] = {{"x", 0.0}, {"y", 1.5}, {"z", -10.0}, {"deg", 60.0},
                                            {"ready", 0.2}, {"wait", {0.0, 0.0}}, {"green", "short"}};
        CrossBehavior cross;
        cross.waypoints = {{0, 0, -4}, {0, 0, -6}};
        cross.speed = 5;
        cross.interval = {0.5, 0.5};
        cross.respawn = true;
        cross.flashStops.push_back({1, {0, 3, -6}, 1, std::nullopt, "left"});
        file.doc.actors[0].behaviors.push_back({BehaviorKind::cross, cross});
        file.doc.spawners[0].position = ScenePoint{0, 0, -4};
        PingRound game(file);
        std::array<int, 3> first{-1, -1, -1}; // Dot turns green, throw seen, blind seen.
        double seconds = 0;
        for (int tick = 1; tick <= 640; ++tick) {
            game.round.step({});
            const auto dot = game.round.hold_dot();
            if (first[0] < 0 && dot && dot->go) first[0] = tick;
            if (first[1] < 0 && !game.round.flash_throws().empty()) first[1] = tick;
            if (first[2] < 0 && game.round.blind().seconds > 0) {
                first[2] = tick;
                seconds = game.round.blind().seconds;
                CHECK(game.round.blind().until > game.round.result().time);
            }
        }
        return std::pair{first, seconds};
    };
    const auto live = run(0), late = run(60);
    for (int i = 0; i < 3; ++i) {
        REQUIRE(live.first[i] > 0);
        CHECK(late.first[i] - live.first[i] == 8);
    }
    CHECK(late.second == doctest::Approx(live.second));
}

TEST_CASE("Ping presents Iso duels late")
{
    const auto run = [](double ping) {
        auto file = ping_drill(ping);
        file.doc.rules.extras["isoDuel"] = {{"dropAt", 0.5}, {"timeout", 1.0}, {"botShield", true}};
        PingRound game(file);
        for (int tick = 1; tick <= 400; ++tick) {
            game.round.step({});
            const auto duel = game.round.iso_duel();
            if (duel && duel->result == "timeout") return tick;
        }
        return -1;
    };
    const int live = run(0);
    REQUIRE(live > 0);
    CHECK(run(60) - live == 8);
}
```

Add `#include <array>`. For Counter Raze Ult, parameterize the existing test "DrillRound Counter Raze ult reports its hold, results and totals" in `sim_abilities.cpp`: move its document setup into a helper, run it at ping 0 and 60 with the same inputs, and check that the first tick where `raze_intercept()->hold` becomes `Hold::free`, and the first tick where `raze_intercept_fx().satchels` is not empty, are each 8 ticks later.

- [ ] **Step 6:** Run the ping tests and the full suite. Expected: PASS.
- [ ] **Step 7:** Commit: `Delay rewards, tagging and round end with ping`.

### Task 7: Client feedback

**Files:** `native/apps/client/drill_session.cpp`, `drill_session.hpp`.

- [ ] **Step 1:** Move the `spawn_hit` lambda in `DrillShotEffects::add` into a private method `spawn_hit(const ShotImpact&, const Vec3& direction, std::span<const DrillBot>, double seconds)`, and add:

```cpp
void DrillShotEffects::confirm(std::span<const PelletResult> pellets,
                               std::span<const DrillBot> bots, double seconds)
{
    for (const auto& pellet : pellets) {
        if (pellet.first) spawn_hit(*pellet.first, pellet.direction, bots, seconds);
        for (const auto& impact : pellet.additional)
            spawn_hit(impact, pellet.direction, bots, seconds);
    }
}
```

- [ ] **Step 2:** After the `round_.pellets()` block in `advance`, add `shot_effects_.confirm(round_.confirmed_pellets(), round_.bots(), fx_time());`.
- [ ] **Step 3:** Change `fired()` to `result().shots > previous_shots_`. The final count can drop when shots after death are not counted.
- [ ] **Step 4: Leak check.** Search `apps/client` for `ability_state()`, `abilities()`, `reOverheal` and `record()` and confirm none shows a server event early. `record()` is only for results and the replay. Fix any leak with `when_presented`.
- [ ] **Step 5:** Commit: `Show confirmed hits when they are presented`.

### Task 8: Setting, round loading and leaderboards

**Files:** Create `app/net-ping.cjs`, `app/ping-setting.js`, `scripts/test-net-ping.cjs`; modify `app/native-round.js`, `app/main.js`, `scripts/test-native-round-preferences.cjs`.

- [ ] **Step 1: Write the failing tests**

`scripts/test-net-ping.cjs`:

```js
const test = require('node:test');
const assert = require('node:assert/strict');
const { KEY, readPing } = require('../app/net-ping.cjs');

test('Simulated ping is clamped and defaults to 0', () => {
  assert.equal(readPing({}), 0);
  assert.equal(readPing({ [KEY]: '60' }), 60);
  assert.equal(readPing({ [KEY]: '900' }), 150);
  assert.equal(readPing({ [KEY]: '-4' }), 0);
  assert.equal(readPing({ [KEY]: 'fast' }), 0);
  assert.equal(readPing(null), 0);
});
```

In `test-native-round-preferences.cjs`, add `'./net-ping.cjs': require('../app/net-ping.cjs')` to `deps`, expose `ping: code => api.pingOf(code)` by keeping the value `register` returns, and add:

```js
test('Simulated ping comes from the player, never from the drill', async t => {
  const host = fakeNative(t, 'win32');
  await host.load({ actors: [], rules: {} }, { 'aim-net-ping-v1': '60' });
  assert.equal(host.last.drill.scene.doc.rules.netPing, 60);
  assert.equal(host.ping('fixture'), 60);
  await host.load({ actors: [], rules: { netPing: 120 } }, {});
  assert.equal('netPing' in host.last.drill.scene.doc.rules, false);
  assert.equal(host.ping('fixture'), 0);
});
```

- [ ] **Step 2:** Run `node --test scripts/test-net-ping.cjs scripts/test-native-round-preferences.cjs`. Expected: FAIL.

- [ ] **Step 3: Implement**

`app/net-ping.cjs`:

```js
// net-ping-v1: simulated ping in milliseconds, saved by ping-setting.js. The engine reads it as rules.netPing.
"use strict";
const KEY = "aim-net-ping-v1";
const MAX = 150;
function readPing(storage) {
  const ms = Math.round(Number(storage?.[KEY]));
  return Number.isFinite(ms) ? Math.min(MAX, Math.max(0, ms)) : 0;
}
module.exports = { KEY, MAX, readPing };
```

`native-round.js`: require it, add `const roundPings = new Map(); // share code -> ping of the last loaded round`, and in `load`, before `const scene = `:

```js
    // net-ping-v1: the player's own setting; a published drill cannot set it.
    const ping = readPing(storage);
    doc.rules = { ...(doc.rules || {}) };
    if (ping) doc.rules.netPing = ping; else delete doc.rules.netPing;
    roundPings.set(code.toLowerCase(), ping);
```

Return `pingOf: (code) => roundPings.get(String(code).toLowerCase()) || 0,` from `register`.

`main.js`, in `aim:workshop:submitScore` after the `watching()` check:

```js
  if (played?.engine === "native" && nativeRoundApi?.pingOf(code)) return { ok: false, notSent: true, reason: "simulated ping was on" };
```

- [ ] **Step 4: Settings row.** `app/ping-setting.js`:

```js
// Settings › General › Mouse: "Simulated ping" (net-ping-v1), saved as localStorage "aim-net-ping-v1".
// native-round.js puts it in the drill's rules for the next round. Same row look as scope-zoom-setting.js.
(() => {
  if (window.__aimPingSetting) return;
  window.__aimPingSetting = true;
  const KEY = "aim-net-ping-v1";
  const read = () => { try { const v = Number(localStorage.getItem(KEY)); return Number.isFinite(v) ? Math.min(150, Math.max(0, v)) : 0; } catch { return 0; } };

  function sync() {
    for (const anchor of document.querySelectorAll('[data-setting="adsMode"]')) {
      let row = anchor.parentElement?.querySelector(".aim-ping-row");
      if (!row) {
        const scope = [...anchor.attributes].filter((a) => a.name.startsWith("data-v-")).map((a) => a.name);
        row = document.createElement("div");
        row.className = "hall-field aim-ping-row";
        row.dataset.setting = "netPing";
        row.innerHTML = '<span class="hall-field-text"><b>Simulated ping</b><small>Everything you react to arrives this late, like an online match. Applies from the next round, in the native engine. Scores are not sent to leaderboards.</small></span>'
          + '<label style="display:flex;align-items:center;gap:12px"><input type="range" min="0" max="150" step="5" aria-label="Simulated ping"><output style="min-width:56px;text-align:right"></output></label>';
        row.querySelector("input").oninput = (event) => {
          try { localStorage.setItem(KEY, event.target.value); } catch {}
          sync();
        };
        for (const el of [row, ...row.querySelectorAll("*")]) for (const a of scope) el.setAttribute(a, "");
        anchor.parentElement.append(row);
      }
      const ping = read(), input = row.querySelector("input"), text = ping ? `${ping} ms` : "Off";
      if (Number(input.value) !== ping) input.value = String(ping);
      if (row.querySelector("output").textContent !== text) row.querySelector("output").textContent = text;
    }
  }
  let queued = false;
  const later = () => { if (queued) return; queued = true; requestAnimationFrame(() => { queued = false; sync(); }); };
  if (window.__aimWatchPage) window.__aimWatchPage(later, { childList: true, subtree: true });
  document.addEventListener("click", () => setTimeout(sync, 30), true);
  sync();
})();
```

In `main.js`, load it next to `SCOPE_ZOOM_SETTING_JS` as `PING_SETTING_JS`, and add `["PING SETTING", PING_SETTING_JS],` after the scope zoom entry in the script list.

- [ ] **Step 5:** Run the two test files, then `npm test` in `app/`. Expected: the new tests pass, and nothing else differs from the `Checks` run on `main`. Tests that need `app/site` files run in CI only.
- [ ] **Step 6:** Commit: `Add simulated ping setting`.

### Task 9: Installer and playtest

- [ ] **Step 1:** Push the branch and start `windows-installer.yml` on it with `signing=none` and `draft=false`. Expected: success. This is the first compile of the client changes.
- [ ] **Step 2:** Download `openVaim-1.6.2-none` from the run and install it on the test machine.
- [ ] **Step 3:** Play the same drills at 0, 35, 60 and 150 ms: a hold, a peek, an anti-flash drill, a tracking drill, Iso duel and Counter Raze Ult. Check that ping 0 feels unchanged, hits and kills arrive late, no blood or sound comes early, deaths behind cover happen, and the results screen appears.
- [ ] **Step 4:** Watch a recorded run and confirm it reports the recorded score.
