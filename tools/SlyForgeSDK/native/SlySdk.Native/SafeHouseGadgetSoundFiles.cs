using System.Buffers.Binary;
using System.IO;

namespace SlySdk.Native;

internal static class SafeHouseGadgetSoundFiles
{
    internal const string ProjectFolder = "assets/audio/gadgets/";
    internal const int MaximumBytes = 4 * 1024 * 1024;
    internal static readonly string[] Events = ["start", "stop", "overheat"];

    internal static string FileName(string id, string soundEvent) => $"{id}-{soundEvent}.wav";
    internal static string ProjectPath(string id, string soundEvent) => ProjectFolder + FileName(id, soundEvent);

    internal static string? GetFile(SafeHouseGadgetDefinitions.Definition definition, string soundEvent) => soundEvent switch
    {
        "start" => definition.StartSoundFile,
        "stop" => definition.StopSoundFile,
        "overheat" => definition.OverheatSoundFile,
        _ => throw new ArgumentOutOfRangeException(nameof(soundEvent))
    };

    internal static SafeHouseGadgetDefinitions.Definition WithFile(
        SafeHouseGadgetDefinitions.Definition definition, string soundEvent, string? file) => soundEvent switch
    {
        "start" => definition with { StartSoundFile = file },
        "stop" => definition with { StopSoundFile = file },
        "overheat" => definition with { OverheatSoundFile = file },
        _ => throw new ArgumentOutOfRangeException(nameof(soundEvent))
    };

    internal static byte[] Import(string path)
    {
        using var source = File.OpenRead(path);
        if (source.Length is < 44 or > MaximumBytes) throw new InvalidDataException("A gadget WAV must be between 44 bytes and 4 MiB.");
        var bytes = new byte[source.Length];
        source.ReadExactly(bytes);
        Validate(bytes);
        return bytes;
    }

    internal static void Validate(ReadOnlySpan<byte> bytes)
    {
        if (bytes.Length is < 44 or > MaximumBytes || !bytes[..4].SequenceEqual("RIFF"u8)
            || !bytes[8..12].SequenceEqual("WAVE"u8)
            || BinaryPrimitives.ReadUInt32LittleEndian(bytes[4..8]) != bytes.Length - 8)
            throw new InvalidDataException("Use a valid WAV file up to 4 MiB.");

        int block = 0, rate = 0, dataLength = -1;
        int offset = 12;
        while (offset + 8 <= bytes.Length)
        {
            var chunk = bytes.Slice(offset, 4);
            uint size = BinaryPrimitives.ReadUInt32LittleEndian(bytes.Slice(offset + 4, 4));
            offset += 8;
            if (size > bytes.Length - offset) throw new InvalidDataException("The WAV contains an incomplete chunk.");
            var payload = bytes.Slice(offset, (int)size);
            if (chunk.SequenceEqual("fmt "u8))
            {
                if (block != 0 || size < 16 || BinaryPrimitives.ReadUInt16LittleEndian(payload) != 1
                    || BinaryPrimitives.ReadUInt16LittleEndian(payload[14..]) != 16)
                    throw new InvalidDataException("Use 16-bit PCM WAV.");
                var channels = BinaryPrimitives.ReadUInt16LittleEndian(payload[2..]);
                rate = BinaryPrimitives.ReadInt32LittleEndian(payload[4..]);
                block = BinaryPrimitives.ReadUInt16LittleEndian(payload[12..]);
                if (channels is < 1 or > 2 || rate is < 8000 or > 48000 || block != channels * 2)
                    throw new InvalidDataException("Use mono or stereo WAV from 8 to 48 kHz.");
            }
            if (chunk.SequenceEqual("data"u8))
            {
                if (dataLength >= 0) throw new InvalidDataException("Use a WAV with one audio data chunk.");
                dataLength = (int)size;
            }
            offset += (int)size + (int)(size & 1);
        }
        if (block == 0 || dataLength < block || dataLength % block != 0 || dataLength / block > rate * 10)
            throw new InvalidDataException("A gadget WAV must contain up to 10 seconds of playable audio.");
    }
}
