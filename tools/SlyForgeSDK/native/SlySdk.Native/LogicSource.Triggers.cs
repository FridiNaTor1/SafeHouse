using System.Text;
using K = SlySdk.Native.LogicKind;

namespace SlySdk.Native;

internal static partial class LogicSource
{
    private sealed partial class Network
    {
        private bool DrivingEvents => Uses(K.VehicleEnter) || Uses(K.VehicleExit);

        private void TriggerFunctions(StringBuilder text)
        {
            // Targets are known at build time. Signal names are validated ASCII
            // identifiers. Enqueue instead of recursively executing the receivers.
            foreach (var group in doc.Nodes.Where(n => n.Kind == K.OnSignal).GroupBy(n => n.Text, StringComparer.Ordinal))
            {
                if (!LogicGraph.ValidSignal(group.Key)) throw new InvalidOperationException("Invalid trigger name");
                text.AppendLine($"void trigger_{group.Key}() {{");
                foreach (var receiver in group)
                {
                    var to = doc.Wires.Single(w => w.From == receiver.Id && w.Output == "next").To;
                    text.AppendLine($"    s.queue[{ids[receiver.Id]}] = {ids[to]};");
                }
                text.AppendLine("}");
            }
        }

        private void SampleState(StringBuilder text)
        {
            if (!doc.Nodes.Any(n => LogicGraph.ReadsState(n.Kind))) return;
            // Do not block unrelated triggers when the player is temporarily absent.
            text.AppendLine("""
                    sly_handle_t playerHandle = 0;
                    entity::State playerState{};
                    int readState = player::entity(playerHandle);
                    if (readState == SLY_OK) readState = entity::state(playerHandle, playerState);
                    if (readState != SLY_OK && readState != SLY_E_NOT_READY && readState != SLY_E_STALE_HANDLE &&
                        readState != SLY_E_BUSY && readState != SLY_E_CONFLICT) return readState;
                    const bool havePlayer = readState == SLY_OK;
                    const unsigned playerFlags = havePlayer ? playerState.flags : 0u;
                """);
            if (DrivingEvents || Uses(K.IsDriving))
                text.AppendLine("    const bool driving = (playerFlags & SLY_ENTITY_DRIVEN_VEHICLE) != 0;");
            if (Uses(K.PlayerSpeed) || Uses(K.VerticalSpeed))
                text.AppendLine("    const auto velocity = (playerFlags & SLY_ENTITY_HAS_VELOCITY) ? playerState.velocity : sly_vec3_t{};");
        }

        internal bool Trigger(StringBuilder text, LogicNode n, int next)
        {
            int i = ids[n.Id];
            if (n.Kind == K.OnSignal) return true;
            if (n.Kind is K.OnTrue or K.OnFalse or K.OnChange)
            {
                string condition = Flag(n, "condition");
                string edge = n.Kind switch
                {
                    K.OnTrue => $"{condition} && !s.inside[{i}]",
                    K.OnFalse => $"!{condition} && s.inside[{i}]",
                    _ => $"s.started && ({condition} != s.inside[{i}])"
                };
                text.AppendLine($"    if ({edge}) s.queue[{i}] = {next};");
                text.AppendLine($"    s.inside[{i}] = {condition};");
                return true;
            }
            if (n.Kind == K.NumberChanged)
            {
                var value = Number(n, "value");
                text.AppendLine($"    if (s.started && s.previous[{i}] != {value}) s.queue[{i}] = {next};");
                text.AppendLine($"    s.previous[{i}] = {value};");
                return true;
            }
            if (n.Kind is K.VehicleEnter or K.VehicleExit)
            {
                string changed = n.Kind == K.VehicleEnter ? "driving && !s.wasDriving" : "!driving && s.wasDriving";
                text.AppendLine($"    if (havePlayer && s.drivingSampled && {changed}) s.queue[{i}] = {next};");
                return true;
            }
            var pulse = n.Kind switch
            {
                K.WaterEnter => "SLY_ENTITY_WATER_ENTER",
                K.Drown => "SLY_ENTITY_DROWN",
                K.Hit => "SLY_ENTITY_HIT",
                K.Burn => "SLY_ENTITY_BURN",
                K.Respawn => "SLY_ENTITY_RESPAWN",
                K.Jump => "SLY_ENTITY_JUMP",
                K.Land => "SLY_ENTITY_LAND",
                K.Death => "SLY_ENTITY_DEATH",
                _ => null
            };
            if (pulse == null) return false;
            text.AppendLine($"    if ((playerFlags & SLY_ENTITY_PLAYER_EVENTS) && (playerFlags & {pulse})) s.queue[{i}] = {next};");
            return true;
        }

        internal void EndTriggers(StringBuilder text)
        {
            if (DrivingEvents)
                text.AppendLine("    if (havePlayer) { s.drivingSampled = true; s.wasDriving = driving; }");
        }
    }
}
