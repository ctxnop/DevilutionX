-- Removes the class maximums of Strength, Magic, Dexterity and Vitality.
--
-- Saves store each of these on 8 bits, so what exceeds 255 is kept in the save file by this mod.
-- Without the mod, such a hero loads with 255. Enabling it again gives the points back as long as
-- the hero was not saved in between.
local events = require("devilutionx.events")
local player = require("devilutionx.player")

player.disableAttributeLimits()

local SavedBits = 255
local attributes = {
  { key = "str", property = "baseStrength" },
  { key = "mag", property = "baseMagic" },
  { key = "dex", property = "baseDexterity" },
  { key = "vit", property = "baseVitality" },
}

events.PlayerSave.add(function(hero, store)
  local excess = {}
  local any = false
  for _, attribute in ipairs(attributes) do
    local points = hero[attribute.property] - SavedBits
    if points > 0 then
      excess[attribute.key] = points
      any = true
    end
  end
  -- Nothing is stored for heroes that never went past the limits, their saves stay as they were.
  store[modName] = any and excess or nil
end)

events.PlayerLoad.add(function(hero, store)
  local excess = store[modName]
  if excess == nil then
    return
  end
  for _, attribute in ipairs(attributes) do
    hero[attribute.property] = hero[attribute.property] + (excess[attribute.key] or 0)
  end
end)
