using System.IO;
using System.Text;

namespace SlySdk.Native;

// Inspect the exact bytes accepted by sly-validate. ABI policy, permissions and
// function body validation stay with guest_preflight.h and the interpreter.
internal sealed record GuestModuleReport(
    GuestModuleReport.Import[] Imports, GuestModuleReport.Export[] Exports,
    int InitialMemoryBytes, int MaximumMemoryBytes, int LinkerStackBytes)
{
    internal sealed record Import(string Module, string Name, string Signature);
    internal sealed record Export(string Name, string Kind, int Index, string? Signature);
    internal int[] ConstantCommands { get; init; } = [];

    internal string Summary =>
        $"wasm32 imports [{string.Join(", ", Imports.Select(i => i.Module + "." + i.Name))}]\n" +
        $"wasm32 exports [{string.Join(", ", Exports.Select(e => e.Name))}]\n" +
        $"wasm32 memory {InitialMemoryBytes / 1024} KiB initial / {MaximumMemoryBytes / 1024} KiB max, " +
        $"linker stack {LinkerStackBytes / 1024} KiB";

    private static void Require(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException("Cannot inspect guest WASM: " + detail);
    }

    private ref struct Reader(ReadOnlySpan<byte> bytes)
    {
        private ReadOnlySpan<byte> remaining = bytes;
        internal bool Empty => remaining.IsEmpty;
        internal int Left => remaining.Length;

        internal ReadOnlySpan<byte> Take(int length)
        {
            Require(length <= remaining.Length, "truncated section");
            var result = remaining[..length];
            remaining = remaining[length..];
            return result;
        }

        internal byte Byte() => Take(1)[0];

        // Guest preflight requires canonical unsigned LEB128 for lengths and indices.
        internal int Number(int limit)
        {
            uint result = 0;
            for (int shift = 0; ; shift += 7) {
                byte b = Byte();
                Require(shift < 28 || b <= 15, "integer overflow");
                result |= (uint)(b & 127) << shift;
                if (b >= 128) continue;
                Require((shift == 0 || b != 0) && result <= limit, "invalid count or index");
                return (int)result;
            }
        }

        internal string Name()
        {
            var name = Take(Number(128));
            // The public ABI uses printable ASCII identifiers only. Never log control bytes.
            Require(!name.IsEmpty && !name.ContainsAnyExceptInRange((byte)33, (byte)126), "invalid symbol");
            return Encoding.ASCII.GetString(name);
        }

        private string Scalar() => Byte() switch {
            0x7f => "i32", 0x7e => "i64", 0x7d => "f32", 0x7c => "f64",
            _ => throw new InvalidDataException("Unsupported WASM scalar type.")
        };

        internal string Signature()
        {
            Require(Byte() == 0x60, "expected function type");
            var args = new string[Number(32)];
            for (int i = 0; i < args.Length; i++) args[i] = Scalar();
            return $"({string.Join(", ", args)}) -> {(Number(1) == 1 ? Scalar() : "void")}";
        }
    }

    // Called after the standalone ABI validator, which enforces mutually
    // exclusive versioned sections. Review the same data the renderer uses.
    internal static void CheckShaderPipeline(byte[] module, GuestLibrary.Info info)
    {
        var file = new Reader(module);
        file.Take(8);
        bool shaders = false, images = false;
        int profiles = 0;
        while (!file.Empty) {
            int kind = file.Byte();
            int size = file.Number(8 * 1024 * 1024);
            var data = new Reader(file.Take(size));
            if (kind!=0) continue;
            var key = data.Take(data.Number(128));
            if (key.StartsWith("slyforge.images."u8)) {
                Require(key.SequenceEqual("slyforge.images.1"u8) && !images && profiles == 1,
                    "images require a preceding v2 section with one shader profile and no earlier images");
                GuestShaderImages.ValidatePayload(data.Take(data.Left));
                images = true;
                continue;
            }
            if (!key.StartsWith("slyforge.shaders."u8)) continue;
            bool pipeline = key.SequenceEqual("slyforge.shaders.2"u8);
            Require(!shaders && (pipeline || key.SequenceEqual("slyforge.shaders.1"u8)),
                "duplicate or unsupported shader section");
            shaders = true;
            // Legacy v1 readers allowed 64 KiB of JSON plus the section name.
            // Keep these modules readable without enlarging the writer's cap.
            Require(!data.Empty && (pipeline ? size : data.Left) <= GuestShaders.MaxSectionBytes,
                "invalid shader section size");
            if (!pipeline) continue;
            Require(info.Id==GuestShaders.Id && info.Kind=="hud" && info.Permissions.Contains("world.read"),
                "Shader pipelines require shader-engine, HUD and world.read.");
            profiles = GuestShaderPipeline.ValidatePack(data.Take(data.Left));
        }
    }

    internal static GuestModuleReport Read(byte[] module)
    {
        const int page = 65536, maxSize = 8 * 1024 * 1024;
        Require(module.Length <= maxSize, "module exceeds 8 MiB");
        var file = new Reader(module);
        Require(file.Take(8).SequenceEqual("\0asm\u0001\0\0\0"u8), "expected WebAssembly v1");
        List<string> types = [], functions = [];
        List<Import> imports = [];
        List<Export> exports = [];
        int[] commands = [];
        int initial = 0, maximum = 0, previous = 0, sections = 0;
        bool code = false;
        while (!file.Empty) {
            Require(++sections <= 64, "too many sections");
            int id = file.Byte();
            var data = new Reader(file.Take(file.Number(maxSize)));
            if (id == 0) continue;
            Require(id > previous && id <= 11 && id != 8, "invalid section order or kind");
            previous = id;
            switch (id) {
                case 1:
                    for (int n = data.Number(512); n > 0; n--) types.Add(data.Signature());
                    break;
                case 2:
                    // Same upper bound as preflight for a HUD with all optional capabilities.
                    const int maxImports = 7 + 1 + 5 + 4; // guest_preflight.h: standalone + service + camera + optional
                    for (int n = data.Number(maxImports); n > 0; n--) {
                        string ns = data.Name(), name = data.Name();
                        Require(data.Byte() == 0, "expected function import");
                        string signature = types[data.Number(types.Count - 1)];
                        imports.Add(new(ns, name, signature));
                        functions.Add(signature);
                    }
                    break;
                case 3:
                    // Definition indices follow imported functions in the same index space.
                    for (int n = data.Number(4096); n > 0; n--)
                        functions.Add(types[data.Number(types.Count - 1)]);
                    break;
                case 5:
                    Require(data.Number(1) == 1 && data.Number(1) == 1, "expected one bounded memory");
                    initial = data.Number(256) * page;
                    maximum = data.Number(256) * page;
                    Require(initial > 0 && initial <= maximum, "invalid memory limits");
                    break;
                case 7:
                    for (int n = data.Number(6); n > 0; n--) {
                        string name = data.Name();
                        Require(!exports.Any(e => e.Name == name), "duplicate export");
                        int kind = data.Byte();
                        if (kind == 2) {
                            Require(name == "memory" && data.Number(0) == 0, "invalid memory export");
                            exports.Add(new(name, "memory", 0, null));
                        } else {
                            int index = data.Number(functions.Count - 1);
                            Require(kind == 0 && index >= imports.Count, "invalid function export");
                            exports.Add(new(name, "function", index, functions[index]));
                        }
                    }
                    break;
                case 10:
                    Require(data.Number(4096) == functions.Count - imports.Count, "function count mismatch");
                    int command = imports.FindIndex(GuestPermissionCommands.IsCommand);
                    var calls = command >= 0 ? new GuestPermissionCommands(functions) : null;
                    for (int i = imports.Count; i < functions.Count; i++) {
                        var body = data.Take(data.Number(1024 * 1024));
                        Require(body.Length >= 2 && body[^1] == 0x0b, "incomplete function body");
                        calls?.Collect(body, i);
                    }
                    if (calls != null) commands = calls.Resolve(command);
                    code = true;
                    break;
                default:
                    continue; // Sections unrelated to imports, exports and memory.
            }
            Require(data.Empty, "trailing section data");
        }
        Require(code && initial > 0 && exports.Any(e => e.Kind == "memory")
            && exports.Any(e => e.Kind == "function"), "incomplete guest module");
        // Stripped modules do not encode a stack size. Report the build setting separately.
        return new(imports.ToArray(), exports.ToArray(), initial, maximum, GuestBuild.LinkerStackBytes)
            { ConstantCommands = commands };
    }
}
