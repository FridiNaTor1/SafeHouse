local Mod = {}

-- SafeHouse calls this hook when the original level is ready.
function Mod.on_world_ready(context)
    if context.world == "v_ext" then
        return "Venice Watch: inspect the boats by the canal"
    end
end

return Mod
