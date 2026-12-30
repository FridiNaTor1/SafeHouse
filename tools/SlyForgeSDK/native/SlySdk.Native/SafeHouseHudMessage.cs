namespace SlySdk.Native;

internal static class SafeHouseHudMessage
{
    internal const int MaximumLength = 80;

    internal static bool IsPrintableAscii(string text) => text.All(character => character is >= ' ' and <= '~');

    internal static string CreateSource(string world, string message)
    {
        if (string.IsNullOrWhiteSpace(world) || !IsPrintableAscii(world))
            throw new ArgumentException("Expected a printable SafeHouse level code.", nameof(world));
        if (string.IsNullOrWhiteSpace(message) || message.Length > MaximumLength || !IsPrintableAscii(message))
            throw new ArgumentException($"Expected a HUD message with 1–{MaximumLength} printable ASCII characters.", nameof(message));

        return $$"""
            -- Show this message when SafeHouse finishes loading the selected world.
            local Mod = {}

            function Mod.on_world_ready(context)
                if context.world == "{{Escape(world)}}" then
                    return "{{Escape(message)}}"
                end

                return nil
            end

            return Mod

            """;
    }

    private static string Escape(string value) => value.Replace("\\", "\\\\").Replace("\"", "\\\"");
}
