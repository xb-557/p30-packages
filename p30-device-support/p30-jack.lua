-- P30 UCM exposes two mutually exclusive HiFi profiles, both with Mic.
local utils = require ("common-utils")
local function target (device)
  for p in device:iterate_params ("EnumRoute") do
    local route = utils.parseParam (p, "EnumRoute")
    if route and route.name == "[Out] Headphones" then
      if route.available == "yes" then return "HiFi (Headphones, Mic)" end
      if route.available == "no" then return "HiFi (Mic, Speaker)" end
    end
  end
end

local function select_output (device)
  local name = target (device)
  if not name then return end
  for p in device:iterate_params ("Profile") do
    local current = utils.parseParam (p, "Profile")
    if not current or not current.name:match ("^HiFi ") or current.name == name then return end
    for q in device:iterate_params ("EnumProfile") do
      local profile = utils.parseParam (q, "EnumProfile")
      if profile and profile.name == name and profile.available ~= "no" then
        device:set_param ("Profile", Pod.Object {
          "Spa:Pod:Object:Param:Profile", "Profile",
          index = tonumber (profile.index), save = false,
        })
        return
      end
    end
  end
end

local devices = ObjectManager { Interest { type = "device" } }
devices:connect ("object-added", function (_, device)
  if device.properties["device.name"] ~= "alsa_card.platform-sound" then return end
  -- Coalesce profile changes while the ALSA monitor creates its nodes.
  local pending
  local function schedule (delay)
    if pending then pending:destroy () end
    pending = Core.timeout_add (delay, function ()
      pending = nil
      select_output (device)
      return false
    end)
  end
  device:connect ("params-changed", function (_, param)
    if param == "EnumRoute" then schedule (300) end
  end)
  schedule (900)
end)
devices:activate ()
