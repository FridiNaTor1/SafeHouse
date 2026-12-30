using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

internal sealed partial class ChatGptPlanClient
{
    // Only public registration metadata belongs here. Never serialize a session,
    // a token response, an email address, an authorization URL or a prompt.
    private sealed record Registration(string ClientId, string SubjectHash, int Number, bool Welcomed)
    {
        internal string Label => $"ChatGPT {Number}";
    }

    private sealed record Preferences(Guid Host, Registration[] Accounts)
    {
        internal string HostId => "urn:uuid:" + Host.ToString("D");

        internal string SubjectHash(string subject) =>
            Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(HostId + "\n" + subject)));

        internal Registration? Find(string? label) =>
            Array.Find(Accounts, entry => entry.Label == label);
    }

    private static string PreferenceDirectory() => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "SlyModTools", "ChatGPT");

    private static void RejectLink(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new IOException();
    }

    // Reading the account picker must never initialize a host. A short-lived
    // exclusive lock covers each read/modify/replace, never browser consent.
    private Preferences? ReadPreferences()
    {
        if (!Path.IsPathFullyQualified(directory)) throw new IOException();
        string path = Path.Combine(directory, "registrations.json");
        if (!File.Exists(path)) return null;
        RejectLink(directory);
        RejectLink(path);
        using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        if (file.Length is <= 0 or > 131072) throw new InvalidDataException();
        var data = JsonSerializer.Deserialize<Preferences>(file);
        if (data is null || data.Host.Version != 4 || data.Accounts is null ||
            data.Accounts.Length > 128 ||
            data.Accounts.Where((a, i) => a is null || a.Number != i + 1 ||
                !IssuedId(a.ClientId) || a.SubjectHash is not { Length: 64 } ||
                !a.SubjectHash.All(char.IsAsciiHexDigit)).Any() ||
            data.Accounts.Select(a => a.ClientId).Distinct(StringComparer.Ordinal).Count() != data.Accounts.Length)
            throw new InvalidDataException();
        return data;
    }

    private Preferences UpdatePreferences(Func<Preferences, Preferences>? update = null)
    {
        try
        {
            if (!Path.IsPathFullyQualified(directory)) throw new IOException();
            Directory.CreateDirectory(directory);
            RejectLink(Directory.GetParent(directory)!.FullName);
            RejectLink(directory);
            using var handle = new FileStream(Path.Combine(directory, "registrations.lock"),
                FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            var prior = ReadPreferences();
            if (prior is null && update is not null) throw new IOException();
            var data = update?.Invoke(prior!) ?? prior ?? new Preferences(Guid.NewGuid(), []);
            if (!ReferenceEquals(prior, data))
            {
                string temporary = Path.Combine(directory, Guid.NewGuid().ToString("N") + ".tmp");
                try
                {
                    using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                    {
                        JsonSerializer.Serialize(stream, data);
                        stream.Flush(true);
                    }
                    File.Move(temporary, Path.Combine(directory, "registrations.json"), overwrite: true);
                }
                finally
                {
                    if (File.Exists(temporary)) File.Delete(temporary);
                }
            }
            return preferences = data;
        }
        catch (ChatGptPlanException) { throw; }
        catch (Exception)
        {
            throw Problem("Studio kan de lokale ChatGPT-registraties niet veilig lezen of opslaan. Controleer de toegangsrechten.",
                "Studio could not safely read or save local ChatGPT registrations. Check folder permissions.");
        }
    }

    private Registration Remember(Preferences starting, string clientId, string subject)
    {
        string fingerprint = starting.SubjectHash(subject);
        var saved = UpdatePreferences(data =>
        {
            if (data.Host != starting.Host) throw InvalidIdentity();
            var account = Array.Find(data.Accounts, a => a.ClientId == clientId);
            if (account is not null)
            {
                if (account.SubjectHash != fingerprint) throw InvalidIdentity();
                return data;
            }
            if (data.Accounts.Length >= 128)
                throw Problem("Kies een eerder geregistreerd ChatGPT-account.",
                    "Choose a previously registered ChatGPT account.");
            var entry = new Registration(clientId, fingerprint, data.Accounts.Length + 1,
                data.Accounts.Any(a => a.SubjectHash == fingerprint && a.Welcomed));
            return data with { Accounts = [.. data.Accounts, entry] };
        });
        return saved.Accounts.Single(a => a.ClientId == clientId);
    }

    internal void AcknowledgeWelcome()
    {
        var current = session;
        if (current is null || !current.Grant.Plan) return;
        UpdatePreferences(data =>
        {
            var account = current.Account;
            if (!data.Accounts.Any(a => a.ClientId == account.ClientId && a.SubjectHash == account.SubjectHash))
                throw InvalidIdentity();
            return data with
            {
                Accounts = data.Accounts.Select(a => a.SubjectHash == account.SubjectHash
                    ? a with { Welcomed = true } : a).ToArray()
            };
        });
    }
}
