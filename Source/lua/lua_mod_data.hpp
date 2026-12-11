#pragma once

#include <string>
#include <string_view>

namespace devilution {

struct Player;

namespace lua {

/**
 * @brief Collects the data that mods store in a save file.
 *
 * Builds the `store` table from `existing` (the content of a "modData" save file, so that the data of
 * mods that are not active is kept), triggers the `PlayerSave` event, and serializes the table again.
 *
 * @return The content for the "modData" save file, empty if no mod stores anything.
 */
std::string SavePlayerModData(Player &player, std::string_view existing);

/**
 * @brief Hands the data stored in a save file to the mods.
 *
 * Builds the `store` table from `data` (the content of a "modData" save file, may be empty)
 * and triggers the `PlayerLoad` event.
 */
void LoadPlayerModData(Player &player, std::string_view data);

} // namespace lua

} // namespace devilution
