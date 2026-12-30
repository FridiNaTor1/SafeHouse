namespace SlySdk.Native;

// Hints only. The validator and the game remain authoritative. Decode instruction
// boundaries in linked wasm32 MVP bodies, never search raw bytes or C++ text.
internal sealed class GuestPermissionCommands(IReadOnlyList<string> signatures)
{
    internal static bool IsCommand(GuestModuleReport.Import i) =>
        i is { Module: "sly", Name: "sly_mod_command", Signature: "(i32, i32, i32, i32, i32) -> i32" };

    // At -Oz helpers like command::request may remain separate functions.
    // Follow only unmodified, directly forwarded arguments back to constants.
    private readonly record struct Parameter(int Function, int Index);
    private readonly int[] arities = signatures.Select(s => s.StartsWith("()", StringComparison.Ordinal)
        ? 0 : s.Count(c => c == ',') + 1).ToArray();
    private readonly Dictionary<Parameter, List<Parameter>> sources = [];
    private int budget = 32768;

    internal int[] Resolve(int command)
    {
        var result = new SortedSet<int>();
        var pending = new Stack<Parameter>();
        var visited = new HashSet<Parameter>();
        pending.Push(new(command, 0));
        while (pending.TryPop(out var target))
        {
            if (!visited.Add(target) || !sources.TryGetValue(target, out var from)) continue;
            foreach (var item in from)
                if (item.Function < 0) result.Add(item.Index);
                else pending.Push(item);
        }
        return result.ToArray();
    }

    // Track a bounded suffix of the operand stack within a straight-line block.
    // Unknowns, computed IDs, indirect calls and control-flow joins prove no ID.
    internal void Collect(ReadOnlySpan<byte> body, int function)
    {
        const int unknown = -1;
        Span<int> stack = stackalloc int[32];
        int top = 0, depth = 1;
        uint modified = 0;
        List<(Parameter Target, Parameter Source)> found = [];
        var code = new Instructions(body);
        for (int n = code.Index(); n > 0 && code.Valid; --n)
        {
            code.Index();
            if (code.Byte() is < 0x7c or > 0x7f) return;
        }
        while (code.Valid && !code.End)
        {
            int op = code.Byte(), value = unknown;
            switch (op)
            {
                case 0x00: case 0x05: case 0x0f: top = 0; continue;
                case 0x01: continue;
                case 0x02: case 0x03: case 0x04:
                    if (code.Byte() is not (0x40 or >= 0x7c and <= 0x7f)) return;
                    ++depth; top = 0; continue;
                case 0x0b:
                    if (--depth == 0)
                    {
                        if (!code.End || !code.Valid) return;
                        foreach (var (target, source) in found)
                        {
                            if (source.Function >= 0 && (modified & (1u << source.Index)) != 0) continue;
                            if (!sources.TryGetValue(target, out var list)) sources.Add(target, list = []);
                            list.Add(source);
                        }
                        return;
                    }
                    top = 0; continue;
                case 0x0c: case 0x0d: code.Index(); top = 0; continue;
                case 0x0e:
                    for (int n = code.Index(); n > 0 && code.Valid; --n) code.Index();
                    code.Index(); top = 0; continue;
                case 0x10:
                    int callee = code.Index();
                    if ((uint)callee >= arities.Length) return;
                    int count = arities[callee];
                    for (int i = 0; i < count && top >= count && budget > 0; ++i)
                    {
                        int arg = stack[top - count + i];
                        if (arg is -1 or 0 or 1 or > 335) continue;
                        found.Add((new(callee, i), arg < -1 ? new(function, -2 - arg) : new(-1, arg)));
                        --budget;
                    }
                    top = 0; continue;
                case 0x11: code.Index(); code.Index(); top = 0; continue;
                case 0x1a: top = Math.Max(0, top - 1); continue;
                case 0x1b: top = Math.Max(0, top - 3); break;
                case 0x20:
                    int local = code.Index();
                    if ((uint)local < arities[function]) value = -2 - local;
                    break;
                case 0x21: case 0x22:
                    int written = code.Index();
                    if ((uint)written < arities[function]) modified |= 1u << written;
                    if (op == 0x21) top = Math.Max(0, top - 1);
                    continue;
                case 0x23: code.Index(); break;
                case 0x24: code.Index(); top = Math.Max(0, top - 1); continue;
                case >= 0x28 and <= 0x35:
                    code.Index(); code.Index(); top = Math.Max(0, top - 1); break;
                case >= 0x36 and <= 0x3e:
                    code.Index(); code.Index(); top = Math.Max(0, top - 2); continue;
                case 0x3f: code.Index(); break;
                case 0x40: code.Index(); top = Math.Max(0, top - 1); break;
                case 0x41: value = code.Constant(); break;
                case 0x42: code.SkipLong(); break;
                case 0x43: code.Skip(4); break;
                case 0x44: code.Skip(8); break;
                case 0x45 or 0x50 or >= 0x67 and <= 0x69 or >= 0x79 and <= 0x7b
                    or >= 0x8b and <= 0x91 or >= 0x99 and <= 0x9f or >= 0xa7 and <= 0xbf:
                    top = Math.Max(0, top - 1); break; // unary or conversion
                case >= 0x46 and <= 0xa6:
                    top = Math.Max(0, top - 2); break; // binary
                default: return; // Skip this function on unsupported instructions.
            }
            if (top == stack.Length) top = 0;
            stack[top++] = value;
        }
    }

    private ref struct Instructions(ReadOnlySpan<byte> bytes)
    {
        private ReadOnlySpan<byte> remaining = bytes;
        internal bool Valid { get; private set; } = true;
        internal bool End => remaining.IsEmpty;
        internal int Byte()
        {
            if (End) { Valid = false; return 0; }
            int b = remaining[0];
            remaining = remaining[1..];
            return b;
        }
        internal void Skip(int n)
        {
            if (n > remaining.Length) Valid = false;
            else remaining = remaining[n..];
        }
        internal void SkipLong()
        {
            for (int i = 0; i < 10; ++i) if (Byte() < 128) return;
            Valid = false;
        }
        // Linked call indices may use a padded five-byte LEB. Only nonnegative
        // signed i32 constants can denote a command in the current ABI.
        internal int Index() => Read(false);
        internal int Constant() => Read(true);
        private int Read(bool signed)
        {
            int value = 0;
            for (int shift = 0; shift <= 28; shift += 7)
            {
                int b = Byte();
                if (shift == 28 && b > (signed ? 7 : 15) && !(signed && b is >= 120 and <= 127))
                    Valid = false;
                value |= (b & 127) << shift;
                if (b < 128) return signed && (b & 64) != 0 ? -1 : value;
            }
            Valid = false;
            return 0;
        }
    }

    // command_session_impl.h and each store's prepare/query. Conditional
    // requirements (e.g. optional audio in a track) are deliberately excluded.
    internal static string[] Required(int id) => id switch
    {
        2 => ["events.subscribe"],
        >= 10 and <= 16 => ["equipment.write"],
        20 or 21 => ["input.read"],
        22 => ["localization.read"],
        30 => ["save.read"],
        31 or 32 => ["save.write"],
        40 or 70 => ["vehicle.read"],
        >= 41 and <= 45 or >= 71 and <= 73 => ["vehicle.write"],
        50 or 51 => ["camera.write"],
        60 or 61 or >= 200 and <= 203 or 208 or 215 => ["entity.write"],
        62 => ["player.write"],
        63 or 207 => ["physics.write"],
        >= 101 and <= 103 => ["physics.read"],
        104 or 105 => ["world.read"],
        106 => ["navigation.read"],
        110 or 111 => ["assets.read"],
        112 or 113 => ["assets.write"],
        120 => ["render.read"],
        >= 121 and <= 123 or >= 260 and <= 264 or 266 or 270 => ["render.write"],
        >= 204 and <= 206 => ["mesh.write"],
        >= 220 and <= 227 => ["render.material.write"],
        235 => ["render.material.read"],
        >= 240 and <= 243 => ["animation.write"],
        >= 255 and <= 257 => ["animation.read"],
        265 => ["render.write", "assets.read"],
        >= 267 and <= 269 => ["effects.write"],
        280 or 281 or 295 => ["interaction.write"],
        282 or 296 => ["gameplay.write"],
        283 or 284 or 297 => ["ai.write"],
        340 => ["world.read", "player.read", "entity.read", "ai.write"],
        355 => ["world.read", "entity.read"],
        >= 285 and <= 288 or 298 => ["mission.write"],
        300 or 302 or 303 or 315 => ["audio.write"],
        301 => ["audio.write", "camera.read"],
        >= 304 and <= 306 or 316 => ["dialogue.write"],
        307 => ["cinematic.write", "camera.write"],
        >= 308 and <= 310 or 317 => ["cinematic.write"],
        320 or 335 => ["level.write"],
        321 or 324 or 326 => ["level.write", "physics.write", "player.write"],
        322 or 323 => ["level.write", "physics.write"],
        325 => ["level.write", "save.write"],
        327 => ["level.write", "physics.write", "terrain.write"],
        _ => []
    };
}
