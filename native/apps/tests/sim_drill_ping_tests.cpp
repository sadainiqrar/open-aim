#include "net_delay.hpp"
#include "sim_drill_fixture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <tuple>
#include <utility>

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

TEST_CASE("Ping ends a cleared round when the kill is presented")
{
    auto file = ping_drill(60);
    RespawnBehavior never; // One kill clears the drill.
    never.delay = {0, 0};
    never.mode = "never";
    file.doc.actors[0].behaviors.push_back({BehaviorKind::respawn, never});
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

TEST_CASE("Ping presents Counter Raze ult late")
{
    const auto run = [](double ping) {
        auto file = ping_drill(ping);
        file.doc.rules.duration = 60;
        file.doc.playerSpawn.position = {0, 0, 12};
        // One 4 s run: 1 s on the ground, then 3 m up until the end.
        auto rows = nlohmann::json::array();
        for (int i = 0; i <= 128; ++i) {
            for (const double v : {0.0, i < 32 ? 0.0 : 300.0, 0.0, 0.0, i < 32 ? 0.0 : 1.0})
                rows.push_back(v);
        }
        const nlohmann::json at{{"x", 0.0}, {"y", 0.0}, {"z", 0.0}};
        file.doc.rules.extras["razeIntercept"] = {
            {"templateId", "bot"},
            {"runs", {{{"wall", "L1"}, {"style", "cancel"}, {"quality", "perfect"},
                       {"seconds", 4.0}, {"fireAt", 3.0}, {"see", 1.0}, {"f", rows},
                       {"events", {{{"t", 0.2}, {"kind", "razeSatchelThrow"}, {"position", at}},
                                   {{"t", 0.4}, {"kind", "razeSatchelStick"}, {"position", at}},
                                   {{"t", 1.0}, {"kind", "razeSatchelBoom"}, {"position", at}}}}}}}};
        PingRound game(file);
        std::array<int, 3> first{-1, -1, -1}; // Released, satchel thrown, rocket fired.
        for (int tick = 1; tick <= 1000; ++tick) {
            const Vec3 d = Vec3{0.0, 3.0, -23.2} - game.round.pose().eye;
            DrillInput input;
            input.movement.view = {std::atan2(-d.x, -d.z),
                                   std::atan2(d.y, std::hypot(d.x, d.z))};
            game.round.step(input);
            const auto raze = game.round.raze_intercept();
            if (first[0] < 0 && raze && raze->hold == DrillRazeIntercept::Hold::free) first[0] = tick;
            if (first[1] < 0 && !game.round.raze_intercept_fx().satchels.empty()) first[1] = tick;
            if (first[2] < 0 && raze && raze->fired) first[2] = tick;
        }
        return first;
    };
    const auto live = run(0), late = run(60);
    for (int i = 0; i < 3; ++i) {
        REQUIRE(live[i] > 0);
        CHECK(late[i] - live[i] == 8);
    }
}
