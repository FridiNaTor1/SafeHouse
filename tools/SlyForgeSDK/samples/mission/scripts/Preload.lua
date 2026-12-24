local Assets = {}

-- Paths relative to the project root.
function Assets.on_preload()
    return {
        "data/Mission.json",
        "scripts/Mission.lua"
    }
end

return Assets
