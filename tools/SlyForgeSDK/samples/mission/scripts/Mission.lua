local Mission = {}

-- This module handles data supplied by the sample runner.
function Mission.on_start(definition)
    assert(type(definition.objectives) == "table" and #definition.objectives > 0)
    return { objectives = definition.objectives, next = 1, complete = false }
end

function Mission.on_event(state, event)
    if state.complete or event.kind ~= "reach" then
        return false
    end
    if event.target ~= state.objectives[state.next] then
        return false
    end

    state.next = state.next + 1
    state.complete = state.next > #state.objectives
    return true
end

return Mission
