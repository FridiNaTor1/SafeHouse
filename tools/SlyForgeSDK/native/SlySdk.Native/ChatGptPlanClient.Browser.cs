using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.IdentityModel.Tokens;

namespace SlySdk.Native;

internal sealed partial class ChatGptPlanClient
{
    private const string Dynamic = "dynamic_agent_client";
    private const string Scopes = "openid profile email offline_access resource.invoke chatgpt.tokens.use.direct";
    private const string CallbackPath = "/auth/callback";

    private sealed class Authorization(string redirect)
    {
        internal readonly string Redirect = redirect;
        internal readonly string State = Base64UrlEncoder.Encode(RandomNumberGenerator.GetBytes(32));
        internal readonly string Nonce = Base64UrlEncoder.Encode(RandomNumberGenerator.GetBytes(32));
        internal readonly string Verifier = Base64UrlEncoder.Encode(RandomNumberGenerator.GetBytes(64));
        internal string Code = "";
        internal string ClientId = "";
    }

    private static bool IssuedId(string? value) => value is { Length: > 0 and <= 256 } && value != Dynamic &&
        value.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-' or '.');

    private static bool Same(string? received, string expected) => received != null &&
        CryptographicOperations.FixedTimeEquals(Encoding.UTF8.GetBytes(received), Encoding.UTF8.GetBytes(expected));

    private async Task<Authorization> AuthorizeAsync(Preferences data, string? clientId, bool consent, CancellationToken ct)
    {
        using var listener = new TcpListener(IPAddress.Loopback, 0) { ExclusiveAddressUse = true };
        try { listener.Start(4); }
        catch (SocketException)
        {
            throw Problem("Kan geen lokale aanmeldpoort openen. Controleer of lokale verbindingen zijn toegestaan.",
                "Could not open the sign-in port. Check that local connections are allowed.");
        }
        string host = "127.0.0.1:" + ((IPEndPoint)listener.LocalEndpoint).Port;
        var auth = new Authorization($"http://{host}{CallbackPath}");
        var parameters = new Dictionary<string, string>
        {
            ["client_id"] = clientId ?? Dynamic,
            ["ext_agent_host_id"] = data.HostId,
            ["response_type"] = "code",
            ["redirect_uri"] = auth.Redirect,
            ["scope"] = Scopes,
            ["resource"] = Resource,
            ["state"] = auth.State,
            ["nonce"] = auth.Nonce,
            ["code_challenge_method"] = "S256",
            ["code_challenge"] = Base64UrlEncoder.Encode(SHA256.HashData(Encoding.ASCII.GetBytes(auth.Verifier)))
        };
        if (clientId is null) parameters["agent_name_hint"] = "SlyForge Studio";
        if (consent) parameters["prompt"] = "consent";
        string query = string.Join("&", parameters.Select(x => x.Key + "=" + Uri.EscapeDataString(x.Value)));
        ct.ThrowIfCancellationRequested();
        try { openBrowser(new Uri(AuthorizeEndpoint + "?" + query)); }
        catch (Exception)
        {
            throw Problem("Kan je standaardbrowser niet openen. Controleer de browserinstellingen.",
                "Could not open your default browser. Check your browser settings.");
        }

        // Browsers may preconnect, send a favicon request or close a spare
        // connection. Only one correctly addressed callback can complete this attempt.
        while (true)
        {
            using var socket = await listener.AcceptTcpClientAsync(ct).ConfigureAwait(false);
            using var deadline = CancellationTokenSource.CreateLinkedTokenSource(ct);
            deadline.CancelAfter(TimeSpan.FromSeconds(3));
            using var stream = socket.GetStream();
            Dictionary<string, string>? values;
            try { values = await ReadCallbackAsync(stream, host, deadline.Token).ConfigureAwait(false); }
            catch (IOException) { continue; }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested) { continue; }
            if (values is null)
            {
                await ReplyAsync(stream, false, deadline.Token).ConfigureAwait(false);
                continue;
            }

            bool valid = Same(values.GetValueOrDefault("state"), auth.State) &&
                (!values.TryGetValue("iss", out var issuer) || issuer == Issuer);
            string? returnedId = values.GetValueOrDefault("client_id");
            string? issued = returnedId ?? clientId;
            string? code = values.GetValueOrDefault("code");
            bool error = values.TryGetValue("error", out var reason);
            bool success = valid && !error && !string.IsNullOrWhiteSpace(code) &&
                IssuedId(issued) && (clientId is null || issued == clientId);
            await ReplyAsync(stream, success, deadline.Token).ConfigureAwait(false);
            if (!valid) throw InvalidIdentity();
            if (error && reason == "access_denied")
                throw Problem("Je hebt de aanmelding of toestemming geweigerd.",
                    "You declined sign-in or permission.");
            if (!success) throw InvalidIdentity();
            auth.ClientId = issued!;
            auth.Code = code!;
            return auth;
        }
    }

    // Bound the loopback HTTP request before decoding it. Never trust a Host
    // header from a different origin, a second query value or a POST body.
    private static async Task<Dictionary<string, string>?> ReadCallbackAsync(
        NetworkStream stream, string host, CancellationToken ct)
    {
        byte[] buffer = new byte[16384];
        int count = 0;
        while (count < buffer.Length)
        {
            int read = await stream.ReadAsync(buffer.AsMemory(count), ct).ConfigureAwait(false);
            if (read == 0) return null;
            count += read;
            int end = buffer.AsSpan(0, count).IndexOf("\r\n\r\n"u8);
            if (end < 0) continue;
            string[] lines = Encoding.ASCII.GetString(buffer, 0, end).Split("\r\n");
            string[] request = lines[0].Split(' ');
            if (request.Length != 3 || request[0] != "GET" || request[2] != "HTTP/1.1" ||
                !request[1].StartsWith(CallbackPath + "?", StringComparison.Ordinal)) return null;
            var hosts = lines.Skip(1).Where(s => s.StartsWith("Host:", StringComparison.OrdinalIgnoreCase)).ToArray();
            if (hosts.Length != 1 || hosts[0][5..].Trim() != host) return null;
            var values = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (string pair in request[1][(CallbackPath.Length + 1)..].Split('&'))
            {
                int split = pair.IndexOf('=');
                if (split <= 0) return null;
                string key = WebUtility.UrlDecode(pair[..split]);
                string value = WebUtility.UrlDecode(pair[(split + 1)..]);
                if (!values.TryAdd(key, value) || value.Any(char.IsControl)) return null;
            }
            return values;
        }
        return null;
    }

    private async Task ReplyAsync(NetworkStream stream, bool received, CancellationToken ct)
    {
        string message = received
            ? T("Ga terug naar SlyForge Studio om de aanmelding te voltooien.",
                "Return to SlyForge Studio to finish signing in.")
            : T("Aanmelding niet voltooid. Ga terug naar SlyForge Studio.",
                "Sign-in did not complete. Return to SlyForge Studio.");
        string status = received ? "200 OK" : "400 Bad Request";
        string response = $"HTTP/1.1 {status}\r\nConnection: close\r\nCache-Control: no-store\r\n" +
            "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n" +
            "Content-Security-Policy: default-src 'none'; frame-ancestors 'none'\r\n" +
            "Content-Type: text/plain; charset=utf-8\r\n" +
            $"Content-Length: {Encoding.UTF8.GetByteCount(message)}\r\n\r\n{message}";
        try { await stream.WriteAsync(Encoding.UTF8.GetBytes(response), ct).ConfigureAwait(false); }
        catch (Exception e) when (e is IOException or OperationCanceledException) { }
    }
}
