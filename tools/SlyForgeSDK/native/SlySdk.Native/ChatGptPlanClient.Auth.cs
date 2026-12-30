using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.IdentityModel.JsonWebTokens;
using Microsoft.IdentityModel.Tokens;

namespace SlySdk.Native;

internal sealed partial class ChatGptPlanClient
{
    private const string AuthorizeEndpoint = Issuer + "/api/accounts/authorize";
    private const string TokenEndpoint = Issuer + "/api/accounts/oauth/token";
    private const string KeysEndpoint = Issuer + "/.well-known/jwks.json";
    private string? revocationEndpoint;
    internal bool RevocationUnconfirmed { get; private set; }

    private async Task DiscoverAsync(CancellationToken ct)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, Issuer + "/.well-known/openid-configuration");
        using var document = await JsonAsync(request, ct).ConfigureAwait(false);
        var config = document.RootElement;
        string? revoke = Text(config, "revocation_endpoint");
        if (Text(config, "issuer") != Issuer || Text(config, "authorization_endpoint") != AuthorizeEndpoint ||
            Text(config, "token_endpoint") != TokenEndpoint || Text(config, "jwks_uri") != KeysEndpoint ||
            revoke != Issuer + "/api/accounts/oauth/revoke")
            throw InvalidIdentity();
        revocationEndpoint = revoke;
    }

    private async Task<bool> SignInAsync(string? label, bool consent, CancellationToken ct)
    {
        var data = UpdatePreferences();
        var selected = data.Find(label);
        if (label is not null && selected is null) throw SignInRequired();
        await DiscoverAsync(ct).ConfigureAwait(false);

        // A rejected one-time code can only be replaced by a fresh flow,
        // keeping the ID issued on the first attempt.
        string? clientId = selected?.ClientId;
        for (int attempt = 0; ; attempt++)
        {
            var auth = await AuthorizeAsync(data, clientId, consent, ct).ConfigureAwait(false);
            clientId = auth.ClientId;
            JsonDocument tokens;
            try
            {
                tokens = await ExchangeAsync(new()
                {
                    ["grant_type"] = "authorization_code",
                    ["client_id"] = clientId,
                    ["code"] = auth.Code,
                    ["code_verifier"] = auth.Verifier,
                    ["redirect_uri"] = auth.Redirect,
                    ["resource"] = Resource
                }, ct).ConfigureAwait(false);
            }
            catch (ChatGptPlanException ex) when (ex.ErrorCode == "invalid_grant" && attempt == 0)
            {
                continue;
            }

            using (tokens)
            {
                var response = tokens.RootElement;
                var previous = session;
                try
                {
                    string subject = await VerifyIdentityAsync(Text(response, "id_token"), auth, ct)
                        .ConfigureAwait(false);
                    if (selected is not null && selected.SubjectHash != data.SubjectHash(subject))
                        throw InvalidIdentity();
                    var account = Remember(data, clientId, subject);
                    var grant = ParseGrant(response);
                    ChatGptModel[] models = grant.Plan ? await GetModelsAsync(grant, ct).ConfigureAwait(false) : [];
                    ct.ThrowIfCancellationRequested();
                    session = new Session(account, grant, models);
                }
                catch
                {
                    string? refresh = Text(response, "refresh_token");
                    if (refresh != previous?.Grant.Refresh)
                        await RevokeAsync(clientId, refresh).ConfigureAwait(false);
                    throw;
                }
                if (previous is not null && previous.Grant.Refresh != session.Grant.Refresh)
                    await RevokeAsync(previous.Account.ClientId, previous.Grant.Refresh).ConfigureAwait(false);
                return true;
            }
        }
    }

    private async Task<string> VerifyIdentityAsync(string? raw, Authorization auth, CancellationToken ct)
    {
        if (string.IsNullOrWhiteSpace(raw) || raw.Length > 65536) throw InvalidIdentity();
        // Always fetch the issuer's current keys for a user-initiated sign-in.
        // Never follow a key URL supplied by an untrusted token.
        using var request = new HttpRequestMessage(HttpMethod.Get, KeysEndpoint);
        using var keys = await JsonAsync(request, ct).ConfigureAwait(false);
        try
        {
            var handler = new JsonWebTokenHandler { MapInboundClaims = false, MaximumTokenSizeInBytes = 65536 };
            var header = handler.ReadJsonWebToken(raw);
            if (header.Alg != SecurityAlgorithms.RsaSha256 || string.IsNullOrWhiteSpace(header.Kid) ||
                header.IsEncrypted) throw InvalidIdentity();
            var signingKey = new JsonWebKeySet(keys.RootElement.GetRawText()).Keys.Single(k =>
                k.Kid == header.Kid && k.Kty == "RSA" && (k.Use is null or "sig") &&
                (k.Alg is null or SecurityAlgorithms.RsaSha256));
            var validation = await handler.ValidateTokenAsync(raw, new TokenValidationParameters
            {
                RequireSignedTokens = true,
                ValidateIssuerSigningKey = true,
                IssuerSigningKey = signingKey,
                TryAllIssuerSigningKeys = false,
                ValidAlgorithms = [SecurityAlgorithms.RsaSha256],
                ValidateIssuer = true,
                ValidIssuer = Issuer,
                ValidateAudience = true,
                RequireAudience = true,
                ValidAudience = auth.ClientId,
                IgnoreTrailingSlashWhenValidatingAudience = false,
                RequireExpirationTime = true,
                ValidateLifetime = true,
                ClockSkew = TimeSpan.FromSeconds(5),
                LogValidationExceptions = false,
                IncludeTokenOnFailedValidation = false
            }).ConfigureAwait(false);
            if (!validation.IsValid || validation.SecurityToken is not JsonWebToken verified)
                throw InvalidIdentity();
            using var claims = JsonDocument.Parse(Base64UrlEncoder.DecodeBytes(verified.EncodedPayload));
            var payload = claims.RootElement;
            string? subject = Text(payload, "sub");
            if (string.IsNullOrWhiteSpace(subject) || !Same(Text(payload, "nonce"), auth.Nonce) ||
                !payload.TryGetProperty("iat", out var issued) || !issued.TryGetInt64(out long timestamp) ||
                timestamp > DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 5 ||
                (payload.TryGetProperty("sid", out _) && string.IsNullOrWhiteSpace(Text(payload, "sid"))) ||
                ((verified.Audiences.Count() > 1 || payload.TryGetProperty("azp", out _)) &&
                    Text(payload, "azp") != auth.ClientId))
                throw InvalidIdentity();
            return subject;
        }
        catch (Exception) { throw InvalidIdentity(); }
    }

    private async Task<JsonDocument> ExchangeAsync(Dictionary<string, string> fields, CancellationToken ct)
    {
        using var request = new HttpRequestMessage(HttpMethod.Post, TokenEndpoint)
        {
            Content = new FormUrlEncodedContent(fields)
        };
        return await JsonAsync(request, ct).ConfigureAwait(false);
    }

    private Grant ParseGrant(JsonElement response, bool refreshing = false)
    {
        if (response.ValueKind != JsonValueKind.Object) throw InvalidIdentity();
        string? access = Text(response, "access_token");
        string? refresh = Text(response, "refresh_token");
        string[] scopes = (Text(response, "scope") ?? "").Split(' ', StringSplitOptions.RemoveEmptyEntries);
        bool plan = scopes.Contains("chatgpt.tokens.use.direct") && scopes.Contains("resource.invoke");
        // A validated identity-only sign-in can omit a bearer token entirely.
        // Keep the account selectable, but never attempt models or inference.
        if (!plan && !refreshing) return new Grant("", refresh, DateTimeOffset.MinValue, false);
        if (!string.Equals(Text(response, "token_type"), "Bearer", StringComparison.OrdinalIgnoreCase) ||
            string.IsNullOrWhiteSpace(access) || access.Length > 65536 || access.Any(char.IsWhiteSpace) ||
            !response.TryGetProperty("expires_in", out var lifetime) || !lifetime.TryGetInt32(out int seconds) ||
            seconds is <= 0 or > 86400 ||
            ((refreshing || scopes.Contains("offline_access")) && string.IsNullOrWhiteSpace(refresh)))
            throw InvalidIdentity();
        return new Grant(access, refresh, DateTimeOffset.UtcNow.AddSeconds(seconds), plan);
    }

    private async Task RefreshAsync(Session current, CancellationToken ct)
    {
        string? refresh = current.Grant.Refresh;
        if (string.IsNullOrEmpty(refresh))
        {
            session = null;
            throw SignInRequired();
        }

        // Once sent, finish this single bounded rotation even when the caller
        // cancels generation. Sign-out waits for the newest refresh token.
        ct.ThrowIfCancellationRequested();
        try
        {
            using var response = await ExchangeAsync(new()
            {
                ["grant_type"] = "refresh_token",
                ["client_id"] = current.Account.ClientId,
                ["refresh_token"] = refresh,
                ["resource"] = Resource
            }, CancellationToken.None).ConfigureAwait(false);
            current.Grant = ParseGrant(response.RootElement, refreshing: true);
        }
        catch (ChatGptPlanException ex) when (ex.ErrorCode is "invalid_grant" or "invalid_refresh_token" or
            "token_expired" or "refresh_token_expired" or "refresh_token_invalidated" or "refresh_token_reused")
        {
            session = null;
            throw;
        }
    }

    private async Task<bool> RevokeAsync(string clientId, string? refresh)
    {
        if (string.IsNullOrEmpty(refresh)) return true;
        if (revocationEndpoint is not null)
        {
            for (int attempt = 0; attempt < 2; attempt++)
            {
                try
                {
                    if (attempt != 0) await Task.Delay(350).ConfigureAwait(false);
                    using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(4));
                    using var request = new HttpRequestMessage(HttpMethod.Post, revocationEndpoint)
                    {
                        Content = new FormUrlEncodedContent(new Dictionary<string, string>
                        {
                            ["client_id"] = clientId,
                            ["token"] = refresh,
                            ["token_type_hint"] = "refresh_token"
                        })
                    };
                    using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead,
                        timeout.Token).ConfigureAwait(false);
                    if (response.StatusCode == HttpStatusCode.OK)
                    {
                        using var body = await response.Content.ReadAsStreamAsync(timeout.Token).ConfigureAwait(false);
                        if (await body.ReadAsync(new byte[1], timeout.Token).ConfigureAwait(false) == 0)
                            return true;
                    }
                    if ((int)response.StatusCode < 500) break;
                }
                catch (Exception) { /* Remote sign-out has a bounded retry. Always clear local credentials. */ }
            }
        }
        RevocationUnconfirmed = true;
        return false;
    }
}
