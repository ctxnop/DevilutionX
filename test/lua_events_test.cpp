#include <filesystem>
#include <fstream>
#include <string_view>

#include <gtest/gtest.h>
#include <sol/sol.hpp>

#include "cursor.h"
#include "diablo.h"
#include "engine/assets.hpp"
#include "engine/sound.h"
#include "game_mode.hpp"
#include "headless_mode.hpp"
#include "inv.h"
#include "items.h"
#include "lua/lua_event.hpp"
#include "lua/lua_global.hpp"
#include "lua/lua_mod_data.hpp"
#include "options.h"
#include "player.h"
#include "tables/itemdat.h"
#include "utils/paths.h"

namespace devilution {
namespace {

constexpr const char MissingMpqAssetsSkipReason[] = "MPQ assets (spawn.mpq or DIABDAT.MPQ) not found - skipping test suite";

class LuaEventsTest : public ::testing::Test {
public:
	static void SetUpTestSuite()
	{
		savedHeadlessMode_ = HeadlessMode;
		savedIsMultiplayer_ = gbIsMultiplayer;
		LoadCoreArchives();
		LoadGameArchives();
		missingMpqAssets_ = !HaveMainData();
		if (missingMpqAssets_)
			return;

		// Use an empty config and pref folder so that no installed or enabled mods are loaded.
		const std::filesystem::path folder = std::filesystem::path(::testing::TempDir()) / "lua_events_test";
		std::filesystem::remove_all(folder);
		std::filesystem::create_directories(folder);
		paths::SetPrefPath(folder.string());
		paths::SetConfigPath(folder.string());
		InitKeymapActions();
		LoadOptions();
		HeadlessMode = true;
	}

	static void TearDownTestSuite()
	{
		HeadlessMode = savedHeadlessMode_;
		gbIsMultiplayer = savedIsMultiplayer_;
	}

	void SetUp() override
	{
		if (missingMpqAssets_) {
			GTEST_SKIP() << MissingMpqAssetsSkipReason;
		}
		Players.resize(1);
		MyPlayer = &Players[0];
		InspectPlayer = MyPlayer;
		gbIsMultiplayer = false;
		gbSoundOn = false;
		LuaInitialize();
	}

	void TearDown() override
	{
		if (missingMpqAssets_)
			return;
		LuaShutdown();
	}

protected:
	/** Runs a chunk the way a mod's init.lua runs and returns its result. */
	static sol::object RunLua(std::string_view code)
	{
		sol::state &lua = GetLuaState();
		const sol::environment env = CreateLuaSandbox();
		return SafeCallResult(lua.safe_script(code, env, sol::script_pass_on_error), /*optional=*/false);
	}

private:
	static inline bool missingMpqAssets_ = false;
	static inline bool savedHeadlessMode_ = false;
	static inline bool savedIsMultiplayer_ = false;
};

TEST_F(LuaEventsTest, OnItemUseIsNotCancelledWithoutHandlers)
{
	const Item item {};
	EXPECT_FALSE(lua::OnItemUse(MyPlayer, &item));
}

TEST_F(LuaEventsTest, OnItemUseIsCancelledIfAnyHandlerReturnsTrue)
{
	const sol::table state = RunLua(R"lua(
		local events = require("devilutionx.events")
		local state = { calls = 0 }
		events.OnItemUse.add(function(player, item) return item.IDidx == 42 end)
		events.OnItemUse.add(function(player, item) state.calls = state.calls + 1 end)
		return state
	)lua");

	Item item {};
	item.IDidx = static_cast<_item_indexes>(42);
	EXPECT_TRUE(lua::OnItemUse(MyPlayer, &item));
	item.IDidx = static_cast<_item_indexes>(43);
	EXPECT_FALSE(lua::OnItemUse(MyPlayer, &item));
	// Every handler runs, even after one has cancelled.
	EXPECT_EQ(state.get<int>("calls"), 2);
}

TEST_F(LuaEventsTest, CancelledItemUseDoesNotConsumeTheItem)
{
	Player &player = *MyPlayer;
	player = {};
	player._pMaxHP = player._pMaxHPBase = Fixed26_6::fromInt(100);
	player._pHitPoints = player._pHPBase = Fixed26_6::fromInt(10);
	InitializeItem(player.InvList[0], IDI_HEAL);
	player._pNumInv = 1;
	pcurs = CURSOR_HAND;

	RunLua(R"lua(
		local events = require("devilutionx.events")
		local items = require("devilutionx.items")
		events.OnItemUse.add(function(player, item) return item.IDidx == items.ItemIndex.Heal end)
	)lua");
	EXPECT_TRUE(UseInvItem(INVITEM_INV_FIRST));
	EXPECT_EQ(player._pNumInv, 1);
	EXPECT_EQ(player._pHitPoints, Fixed26_6::fromInt(10));

	// Without a cancelling handler the potion is drunk as usual.
	LuaShutdown();
	LuaInitialize();
	EXPECT_TRUE(UseInvItem(INVITEM_INV_FIRST));
	EXPECT_EQ(player._pNumInv, 0);
}

TEST_F(LuaEventsTest, ModDataRoundTripsThroughSaveAndLoadEvents)
{
	Player &player = *MyPlayer;
	player = {};
	player._pBaseStr = 400;

	RunLua(R"lua(
		local events = require("devilutionx.events")
		events.PlayerSave.add(function(player, store)
			store.testmod = {
				excess = player.baseStrength - 255,
				ratio = 0.5,
				flag = true,
				name = "x\0y",
				nested = { 1, 2, { deep = false } },
			}
		end)
		events.PlayerLoad.add(function(player, store)
			local data = store.testmod
			if data then
				player.baseStrength = 255 + data.excess
				assert(data.ratio == 0.5 and math.type(data.excess) == "integer")
				assert(data.flag == true and data.name == "x\0y" and data.nested[3].deep == false)
			end
		end)
	)lua");

	const std::string saved = lua::SavePlayerModData(player, "");
	ASSERT_FALSE(saved.empty());

	player._pBaseStr = 255;
	lua::LoadPlayerModData(player, saved);
	EXPECT_EQ(player._pBaseStr, 400);

	// The data of a mod that is not active survives a save.
	LuaShutdown();
	LuaInitialize();
	const std::string resaved = lua::SavePlayerModData(player, saved);
	EXPECT_EQ(resaved, saved);

	// Malformed data is ignored instead of crashing.
	lua::LoadPlayerModData(player, "garbage");
}

TEST_F(LuaEventsTest, UnlimitedStatsModKeepsPointsAboveWhatSavesHold)
{
	Player &player = *MyPlayer;
	player = {};
	CreatePlayer(player, HeroClass::Warrior);
	player._pBaseStr = 600;
	player._pBaseVit = 100;

	// Same script as assets/lua/mods/unlimited_stats/init.lua, run as that mod.
	const std::filesystem::path script = std::filesystem::path(__FILE__).parent_path().parent_path() / "assets" / "lua" / "mods" / "unlimited_stats" / "init.lua";
	std::ifstream file(script);
	ASSERT_TRUE(file.is_open());
	const std::string code((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	sol::environment env = CreateLuaSandbox();
	env["modName"] = "unlimited_stats";
	SafeCallResult(GetLuaState().safe_script(code, env, sol::script_pass_on_error), /*optional=*/false);

	EXPECT_GT(player.GetMaximumAttributeValue(CharacterAttribute::Strength), 100000);

	const std::string saved = lua::SavePlayerModData(player, "");
	ASSERT_FALSE(saved.empty());
	player._pBaseStr = 255; // What the 8 bit save field holds.
	lua::LoadPlayerModData(player, saved);
	EXPECT_EQ(player._pBaseStr, 600);
	EXPECT_EQ(player._pBaseVit, 100);

	// A hero within the usual limits leaves nothing in the save.
	player._pBaseStr = 200;
	EXPECT_TRUE(lua::SavePlayerModData(player, "").empty());
}

} // namespace
} // namespace devilution
