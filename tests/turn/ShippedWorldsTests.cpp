#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <format>
#include <string>

#include "TestPaths.h"
#include "core/World.h"
#include "grammar/Check.h"
#include "turn/ResolveGrammar.h"

using namespace morpheus;

// Every world shipped in game_projects/ must load, its id must match its folder, and its resolve grammar must accept
// a plain proposal, so a broken or renamed world fails here rather than in the app. The checks stay generic on
// purpose: some worlds are playtest scenarios whose contents a tester should not read in a test.
TEST_CASE("Every shipped world under game_projects loads and its resolve grammar accepts a plain proposal", "[world]")
{
    const std::filesystem::path projectsDir = test::RepoDir() / "game_projects";
    int worldCount = 0;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(projectsDir)) {
        // The app treats only folders with a world.json as worlds.
        if (!entry.is_directory() || !std::filesystem::exists(entry.path() / "world.json")) {
            continue;
        }
        const std::string folderName = entry.path().filename().string();
        INFO("world folder: " << folderName);
        const core::World world = core::LoadWorld(entry.path());
        CHECK(world.id == folderName);
        CHECK_FALSE(world.lore.empty());

        // One check on the world's first stat and difficulty, no changes; notes only in assisted mode.
        const bool assisted = world.defaultMemoryMode == core::MemoryMode::Assisted;
        const std::string grammar = turn::BuildResolveGrammar(world, world.initialState, world.defaultMemoryMode);
        const std::string proposal = std::format(
            R"({{"intent":"look around","checks":[{{"stat":"{}","difficulty":"{}","stakes":"notice something","on_success":[],"on_failure":[]}}],"changes":[]{}}})",
            world.stats.front(), world.difficulties.begin()->first, assisted ? R"(,"notes":[])" : "");
        CHECK(grammar::Check(grammar, proposal).empty());
        ++worldCount;
    }
    CHECK(worldCount >= 3);
}
