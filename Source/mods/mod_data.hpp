#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace devilution {

/**
 * @brief Data that a single mod stores in a save file.
 *
 * The engine does not interpret the payload, it only keeps it next to the data of the original save format.
 */
struct ModDataSection {
	/** @brief Name of the mod that owns the data. */
	std::string name;
	std::string payload;

	friend bool operator==(const ModDataSection &, const ModDataSection &) = default;
};

/**
 * @brief Serializes sections to the content of the "modData" save file.
 *
 * Layout (little endian): uint32 format version, uint32 section count, then for each section
 * uint32 name length, name, uint32 payload length, payload.
 */
std::string EncodeModData(const std::vector<ModDataSection> &sections);

/**
 * @brief Parses the content of a "modData" save file.
 * @return nullopt if the data is malformed or comes from a newer format version.
 */
std::optional<std::vector<ModDataSection>> DecodeModData(std::string_view data);

} // namespace devilution
