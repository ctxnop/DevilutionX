#include "lua/lua_mod_data.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sol/sol.hpp>

#include "lua/lua_global.hpp"
#include "mods/mod_data.hpp"
#include "player.h"
#include "utils/log.hpp"

namespace devilution {

namespace lua {

namespace {

enum class ValueTag : uint8_t {
	False,
	True,
	Integer,
	Number,
	String,
	Table,
};

constexpr int MaxTableDepth = 32;

void AppendBytes(std::string &out, uint64_t value, int size)
{
	for (int i = 0; i < size; ++i)
		out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
}

bool ReadBytes(std::string_view &data, uint64_t &value, int size)
{
	if (data.size() < static_cast<size_t>(size))
		return false;
	value = 0;
	for (int i = 0; i < size; ++i)
		value |= static_cast<uint64_t>(static_cast<uint8_t>(data[i])) << (8 * i);
	data.remove_prefix(size);
	return true;
}

bool IsSerializable(const sol::object &value)
{
	switch (value.get_type()) {
	case sol::type::boolean:
	case sol::type::number:
	case sol::type::string:
	case sol::type::table:
		return true;
	default:
		return false;
	}
}

/** @brief Serializes booleans, numbers, strings and tables. Entries holding anything else are skipped. */
void SerializeValue(std::string &out, const sol::object &value, int depth)
{
	switch (value.get_type()) {
	case sol::type::boolean:
		out.push_back(static_cast<char>(value.as<bool>() ? ValueTag::True : ValueTag::False));
		break;
	case sol::type::number: {
		lua_State *L = value.lua_state();
		value.push();
		const bool isInteger = lua_isinteger(L, -1) != 0;
		lua_pop(L, 1);
		if (isInteger) {
			out.push_back(static_cast<char>(ValueTag::Integer));
			AppendBytes(out, static_cast<uint64_t>(value.as<int64_t>()), 8);
		} else {
			out.push_back(static_cast<char>(ValueTag::Number));
			const double number = value.as<double>();
			uint64_t bits;
			static_assert(sizeof(bits) == sizeof(number));
			memcpy(&bits, &number, sizeof(bits));
			AppendBytes(out, bits, 8);
		}
		break;
	}
	case sol::type::string: {
		const std::string text = value.as<std::string>();
		out.push_back(static_cast<char>(ValueTag::String));
		AppendBytes(out, text.size(), 4);
		out.append(text);
		break;
	}
	case sol::type::table: {
		// Lua iterates tables in no particular order, sort the entries so that the same data always gives the same bytes.
		std::vector<std::pair<std::string, std::string>> entries;
		if (depth < MaxTableDepth) {
			const sol::table table = value.as<sol::table>();
			for (const auto &[key, entry] : table) {
				if (!IsSerializable(key) || key.get_type() == sol::type::table || !IsSerializable(entry))
					continue;
				std::pair<std::string, std::string> &serialized = entries.emplace_back();
				SerializeValue(serialized.first, key, depth + 1);
				SerializeValue(serialized.second, entry, depth + 1);
			}
			std::sort(entries.begin(), entries.end());
		} else {
			LogError("Mod data is nested more than {} levels deep, the remainder is dropped", MaxTableDepth);
		}
		out.push_back(static_cast<char>(ValueTag::Table));
		AppendBytes(out, entries.size(), 4);
		for (const auto &[key, entry] : entries) {
			out.append(key);
			out.append(entry);
		}
		break;
	}
	default:
		break;
	}
}

std::optional<sol::object> DeserializeValue(sol::state_view lua, std::string_view &data, int depth)
{
	uint64_t raw;
	if (!ReadBytes(data, raw, 1))
		return std::nullopt;
	switch (static_cast<ValueTag>(raw)) {
	case ValueTag::False:
		return sol::make_object(lua, false);
	case ValueTag::True:
		return sol::make_object(lua, true);
	case ValueTag::Integer:
		if (!ReadBytes(data, raw, 8))
			return std::nullopt;
		return sol::make_object(lua, static_cast<int64_t>(raw));
	case ValueTag::Number: {
		if (!ReadBytes(data, raw, 8))
			return std::nullopt;
		double number;
		memcpy(&number, &raw, sizeof(number));
		return sol::make_object(lua, number);
	}
	case ValueTag::String: {
		if (!ReadBytes(data, raw, 4) || data.size() < raw)
			return std::nullopt;
		sol::object text = sol::make_object(lua, std::string(data.substr(0, raw)));
		data.remove_prefix(raw);
		return text;
	}
	case ValueTag::Table: {
		if (depth >= MaxTableDepth || !ReadBytes(data, raw, 4))
			return std::nullopt;
		sol::table table = lua.create_table();
		for (uint64_t i = 0; i < raw; ++i) {
			std::optional<sol::object> key = DeserializeValue(lua, data, depth + 1);
			if (!key.has_value())
				return std::nullopt;
			std::optional<sol::object> entry = DeserializeValue(lua, data, depth + 1);
			if (!entry.has_value())
				return std::nullopt;
			table[*key] = *entry;
		}
		return sol::make_object(lua, table);
	}
	}
	return std::nullopt;
}

/** @brief Builds the table handed to the events: one entry per mod, holding the data of that mod. */
sol::table CreateStore(sol::state_view lua, std::string_view data)
{
	sol::table store = lua.create_table();
	if (data.empty())
		return store;
	const std::optional<std::vector<ModDataSection>> sections = DecodeModData(data);
	if (!sections.has_value()) {
		LogError("Ignoring malformed mod data in the save file");
		return store;
	}
	for (const ModDataSection &section : *sections) {
		std::string_view payload = section.payload;
		std::optional<sol::object> value = DeserializeValue(lua, payload, 0);
		if (!value.has_value() || !payload.empty()) {
			LogError("Ignoring malformed mod data of \"{}\" in the save file", section.name);
			continue;
		}
		store[section.name] = *value;
	}
	return store;
}

void TriggerEvent(std::string_view name, Player &player, const sol::table &store)
{
	sol::table *events = GetLuaEvents();
	if (events == nullptr)
		return;
	const auto trigger = events->traverse_get<std::optional<sol::object>>(name, "trigger");
	if (!trigger.has_value() || !trigger->is<sol::protected_function>()) {
		LogError("events.{}.trigger is not a function", name);
		return;
	}
	const sol::protected_function fn = trigger->as<sol::protected_function>();
	SafeCallResult(fn(&player, store), /*optional=*/true);
}

} // namespace

std::string SavePlayerModData(Player &player, std::string_view existing)
{
	if (GetLuaEvents() == nullptr)
		return std::string(existing);
	sol::state_view lua = GetLuaState();
	const sol::table store = CreateStore(lua, existing);
	TriggerEvent("PlayerSave", player, store);

	std::vector<ModDataSection> sections;
	for (const auto &[key, value] : store) {
		if (key.get_type() != sol::type::string || !IsSerializable(value))
			continue;
		ModDataSection &section = sections.emplace_back();
		section.name = key.as<std::string>();
		SerializeValue(section.payload, value, 0);
	}
	if (sections.empty())
		return {};
	std::sort(sections.begin(), sections.end(), [](const ModDataSection &a, const ModDataSection &b) { return a.name < b.name; });
	return EncodeModData(sections);
}

void LoadPlayerModData(Player &player, std::string_view data)
{
	if (GetLuaEvents() == nullptr)
		return;
	sol::state_view lua = GetLuaState();
	TriggerEvent("PlayerLoad", player, CreateStore(lua, data));
}

} // namespace lua

} // namespace devilution
