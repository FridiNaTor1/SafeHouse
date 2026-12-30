using System;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Web;
using Microsoft.IdentityModel.JsonWebTokens;
using Microsoft.IdentityModel.Tokens;

namespace SlySdk.Native;

// Uses an ephemeral local signing key, synthetic grants, and an in-process
// transport. Only the exact IPv4 loopback callback reaches the network stack.
internal static class ChatGptPlanOfflineTests
{
    private static void Check(bool success, string scenario)
    {
        if (!success) throw new InvalidOperationException("SIWC offline check failed: " + scenario);
    }

    private static async Task<ChatGptPlanException> RejectAsync(Func<Task> run, string scenario)
    {
        try { await run(); }
        catch (ChatGptPlanException e)
        {
            Check(!e.ToString().Contains("offline-marker", StringComparison.Ordinal), "redacted " + scenario);
            return e;
        }
        throw new InvalidOperationException("SIWC unexpectedly accepted " + scenario);
    }

    internal static async Task RunAsync(string root)
    {
        string path = Path.Combine(root, "siwc-" + Guid.NewGuid().ToString("N"));
        string label, host;
        using var keys = RSA.Create(2048);
        var fake = new Provider(keys);
        await using (var client = new ChatGptPlanClient(true, path, fake, fake.Browse))
        {
            Check(!Directory.Exists(path) && !client.IsConnected && fake.Calls == 0, "passive initialization");
            await RejectAsync(() => client.GenerateAsync("test", "test"), "signed-out request");
            Check(!Directory.Exists(path) && fake.Calls == 0, "no implicit registration");

            fake.ShortLived = true;
            await client.ConnectAsync();
            await fake.Callback;
            label = client.AccountLabel;
            host = fake.Host;
            Check(client.IsConnected && client.CanUsePlan && client.ShowWelcome && client.Accounts.Single() == label,
                "registration and plan");
            Check(fake.NewRegistration && host.StartsWith("urn:uuid:") && Guid.Parse(host[9..]).Version == 4,
                "persistent host");
            Check(client.Models.Count == 2 && client.Model == "offline-b" && client.Models[1].DisplayName == "A",
                "visible model list in server order");
            client.AcknowledgeWelcome();
            Check(!client.ShowWelcome, "welcome acknowledgement");
            client.Model = "offline-a";
            Check(await client.GenerateAsync("offline instructions", "offline text") == "αβ",
                "UTF-8 stream through completion");
            Check(fake.Rotations == 1 && fake.Posts == 1 && fake.PayloadChecked && fake.VerifiedPkce,
                "PKCE, token rotation, supported body and selected model");

            fake.Mode = "cut";
            await RejectAsync(() => client.GenerateAsync("test", "test"), "missing completion");
            fake.Mode = "incomplete";
            await RejectAsync(() => client.GenerateAsync("test", "test"), "incomplete stream");
            fake.Mode = "failed";
            var limit = await RejectAsync(() => client.GenerateAsync("test", "test"), "mid-stream limit");
            Check(limit.UsageLimit && limit.HttpStatus == 200 && limit.RequestId == "req_offline" &&
                client.IsConnected, "stream failure recovery");
            fake.Mode = "unavailable";
            var unavailable = await RejectAsync(() => client.GenerateAsync("test", "test"), "503 detail");
            Check(unavailable.HttpStatus == 503 && unavailable.BodyShape == "detail" &&
                client.CanUsePlan && fake.Posts == 5 && fake.Rotations == 1, "no implicit retry");

            fake.Mode = "wait";
            var pending = client.GenerateAsync("test", "test");
            await fake.Pending.Task.WaitAsync(TimeSpan.FromSeconds(4));
            await RejectAsync(() => client.GenerateAsync("test", "test"), "overlapping action");
            client.Cancel();
            try { await pending; throw new InvalidOperationException("SIWC did not cancel"); }
            catch (OperationCanceledException) { }
            Check(client.CanUsePlan && fake.Posts == 6, "cancel preserves session");
            fake.Mode = "revoke-retry";
            Check(await client.DisconnectAsync() && !client.IsConnected && fake.Revokes == 2 &&
                fake.Revoked == "offline-marker-renewed", "revoke latest rotated token after retry");
            Check(!Directory.GetFiles(path).Any(p => File.ReadAllText(p).Contains("offline-marker")),
                "no stored token, subject or prompt");
        }

        fake = new Provider(keys);
        await using (var client = new ChatGptPlanClient(false, path, fake, fake.Browse))
        {
            Check(!client.IsConnected && client.Accounts.Single() == label && fake.Calls == 0, "restart");
            fake.Mode = "no-plan";
            await client.ConnectAsync(label);
            await fake.Callback;
            Check(client.IsConnected && !client.CanUsePlan && fake.Host == host && !fake.NewRegistration &&
                !fake.Reconsent && fake.Catalogs == 0, "saved client, no plan permission");
            await RejectAsync(() => client.GenerateAsync("test", "test"), "missing grant");
            Check(fake.Posts == 0, "blocked inference");
            fake.Mode = "";
            await client.EnablePlanAsync();
            await fake.Callback;
            Check(client.CanUsePlan && fake.Reconsent && !client.ShowWelcome && fake.Catalogs == 1,
                "explicit consent without duplicate welcome");

            foreach (string mode in new[] { "state", "client", "deny", "discovery", "nonce", "audience",
                "issuer", "signature", "expired", "subject" })
            {
                fake.Mode = mode;
                int exchanges = fake.Exchanges;
                await RejectAsync(() => client.ConnectAsync(label), mode);
                await fake.Callback;
                if (mode is "state" or "client" or "deny" or "discovery")
                    Check(fake.Exchanges == exchanges, "no exchange on " + mode);
                Check(client.AccountLabel == label && client.CanUsePlan && client.Accounts.Count == 1,
                    "account isolation on " + mode);
            }
            fake.Mode = "second";
            fake.ShortLived = true;
            await client.ConnectAsync();
            await fake.Callback;
            Check(client.AccountLabel != label && client.Accounts.Count == 2 && client.ShowWelcome &&
                fake.Host == host, "second registration");
            fake.Mode = "terminal";
            var expired = await RejectAsync(() => client.GenerateAsync("test", "test"), "terminal refresh");
            Check(expired.ErrorCode == "invalid_grant" && !client.IsConnected && client.Accounts.Count == 2 &&
                fake.Posts == 0, "rotating session invalidation");
            fake.ShortLived = false;
            fake.Mode = "";
            await client.ConnectAsync(label);
            await fake.Callback;
            fake.Mode = "revoke-fail";
            Check(!await client.DisconnectAsync() && !client.IsConnected && client.RevocationUnconfirmed,
                "unconfirmed remote revocation");
        }
    }

    private sealed class Provider(RSA keys) : HttpMessageHandler
    {
        private const string Issuer = "https://auth.openai.com";
        private const string Resource = "https://api.openai.com/v1";
        private const string Token = Issuer + "/api/accounts/oauth/token";
        private const string Revoke = Issuer + "/api/accounts/oauth/revoke";
        private const string Jwks = Issuer + "/.well-known/jwks.json";
        private const string Authorize = Issuer + "/api/accounts/authorize";
        internal string Mode = "", Host = "", Revoked = "";
        internal int Calls, Catalogs, Posts, Revokes, Exchanges, Rotations;
        internal bool NewRegistration, Reconsent, VerifiedPkce, PayloadChecked, ShortLived;
        internal Task Callback = Task.CompletedTask;
        internal readonly TaskCompletionSource Pending = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private NameValueCollection query = new();
        private string issued = "";
        private string access = "";
        private readonly HashSet<string> states = new(StringComparer.Ordinal);

        internal void Browse(Uri url)
        {
            Check(url.GetLeftPart(UriPartial.Path) == Authorize, "authorize endpoint");
            query = HttpUtility.ParseQueryString(url.Query);
            NewRegistration = query["client_id"] == "dynamic_agent_client";
            Reconsent = query["prompt"] == "consent";
            Host = query["ext_agent_host_id"]!;
            issued = NewRegistration ? (Mode == "second" ? "oaiapp_second" : "oaiapp_first") : query["client_id"]!;
            Check(query["agent_name_hint"] == (NewRegistration ? "SlyForge Studio" : null) &&
                query["scope"]!.Contains("chatgpt.tokens.use.direct") && query["resource"] == Resource &&
                query["response_type"] == "code" && query["code_challenge_method"] == "S256" &&
                states.Add(query["state"]!) && !url.AbsoluteUri.Contains("offline-marker"), "authorization query");
            var loopback = new Uri(query["redirect_uri"]!);
            Check(loopback.Scheme == "http" && loopback.Host == "127.0.0.1" &&
                loopback.AbsolutePath == "/auth/callback" && loopback.Query == "", "exact callback");
            string state = Mode == "state" ? "different" : query["state"]!;
            string extra = Mode == "client" ? "&client_id=other" : NewRegistration ? "&client_id=" + issued : "";
            string result = Mode == "deny" ? "&error=access_denied" : "&code=offline-marker-code";
            Callback = SendCallbackAsync(new Uri(loopback, "?state=" + state + extra + result));
        }

        private static async Task SendCallbackAsync(Uri url)
        {
            using var transport = new SocketsHttpHandler { AllowAutoRedirect = false, UseProxy = false };
            using var client = new HttpClient(transport) { Timeout = TimeSpan.FromSeconds(5) };
            using var response = await client.GetAsync(url).ConfigureAwait(false);
            Check(!(await response.Content.ReadAsStringAsync().ConfigureAwait(false)).Contains("offline-marker"),
                "no code in browser response");
        }

        private string Identity()
        {
            using var other = Mode == "signature" ? RSA.Create(2048) : null;
            var signingKey = new RsaSecurityKey(other ?? keys) { KeyId = "test" };
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            var payload = new
            {
                iss = Mode == "issuer" ? "https://invalid.example" : Issuer,
                aud = Mode == "audience" ? "other" : issued,
                sub = Mode is "subject" or "second" ? "offline-marker-two" : "offline-marker-one",
                nonce = Mode == "nonce" ? "mismatch" : query["nonce"],
                iat = now - 120, nbf = now - 120, exp = Mode == "expired" ? now - 60 : now + 900
            };
            return new JsonWebTokenHandler().CreateToken(JsonSerializer.Serialize(payload),
                new SigningCredentials(signingKey, SecurityAlgorithms.RsaSha256));
        }

        private static HttpResponseMessage Json(object body, int status = 200) =>
            new((HttpStatusCode)status)
            {
                Content = new StringContent(JsonSerializer.Serialize(body), Encoding.UTF8, "application/json")
            };

        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
        {
            Calls++;
            string url = request.RequestUri!.AbsoluteUri;
            Check(!url.Contains("offline-marker"), "no credentials in URL");
            if (url == Issuer + "/.well-known/openid-configuration")
                return Json(new
                {
                    issuer = Issuer, token_endpoint = Token, authorization_endpoint = Authorize,
                    jwks_uri = Jwks, revocation_endpoint = Mode == "discovery" ? "https://invalid.example" : Revoke
                });
            if (url == Jwks)
            {
                var pub = keys.ExportParameters(false);
                var key = new { kid = "test", use = "sig", alg = "RS256", kty = "RSA",
                    n = Base64UrlEncoder.Encode(pub.Modulus!), e = Base64UrlEncoder.Encode(pub.Exponent!) };
                return Json(new { keys = new[] { key } });
            }
            if (url == Token || url == Revoke)
            {
                var form = HttpUtility.ParseQueryString(await request.Content!.ReadAsStringAsync(ct));
                Check(request.Method == HttpMethod.Post && form["client_secret"] == null &&
                    form["client_id"] != "dynamic_agent_client", "public token request");
                if (url == Revoke)
                {
                    Revokes++;
                    Revoked = form["token"]!;
                    Check(form["token_type_hint"] == "refresh_token", "revocation hint");
                    if (Mode == "revoke-fail" || (Mode == "revoke-retry" && Revokes == 1))
                        return Json(new { detail = "offline-marker" }, 503);
                    return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent([]) };
                }
                Check(form["client_id"] == issued && form["resource"] == Resource, "token client binding");
                bool rotation = form["grant_type"] == "refresh_token";
                if (rotation)
                {
                    Rotations++;
                    Check(form["refresh_token"] == "offline-marker-initial" && form["scope"] == null,
                        "rotating grant");
                    if (Mode == "terminal") return Json(new { error = "invalid_grant" }, 400);
                }
                else
                {
                    Exchanges++;
                    string verifier = form["code_verifier"]!;
                    VerifiedPkce = form["code"] == "offline-marker-code" && form["redirect_uri"] == query["redirect_uri"]
                        && form["grant_type"] == "authorization_code" && verifier.Length is >= 43 and <= 128 &&
                        query["code_challenge"] == Base64UrlEncoder.Encode(SHA256.HashData(Encoding.ASCII.GetBytes(verifier)));
                    Check(VerifiedPkce, "PKCE verifier");
                }
                access = rotation ? "offline-marker-refreshed" : "offline-marker-access";
                if (Mode == "no-plan")
                    return Json(new { id_token = Identity(), scope = "openid profile email" });
                return Json(new
                {
                    access_token = access, token_type = "Bearer",
                    refresh_token = rotation ? "offline-marker-renewed" : "offline-marker-initial",
                    expires_in = ShortLived && !rotation ? 5 : 3600, id_token = rotation ? null : Identity(),
                    scope = query["scope"]
                });
            }
            Check(request.Headers.Authorization?.Scheme == "Bearer" &&
                request.Headers.Authorization.Parameter == access, "bearer binding");
            if (url == Resource + "/models")
            {
                Catalogs++;
                return Json(new { models = new[]
                {
                    new { slug = "hidden", visibility = "hide", display_name = "Hidden" },
                    new { slug = "offline-b", visibility = "list", display_name = "B" },
                    new { slug = "offline-a", visibility = "list", display_name = "A" }
                } });
            }
            Check(url == Resource + "/responses" && request.Method == HttpMethod.Post, "responses endpoint");
            Posts++;
            using var body = JsonDocument.Parse(await request.Content!.ReadAsStringAsync(ct));
            var obj = body.RootElement;
            PayloadChecked = obj.EnumerateObject().Count() == 5 && obj.GetProperty("model").GetString() == "offline-a"
                && obj.GetProperty("instructions").GetString() == "offline instructions"
                && obj.GetProperty("input")[0].GetProperty("content").GetString() == "offline text"
                && !obj.GetProperty("store").GetBoolean() && obj.GetProperty("stream").GetBoolean();
            if (Mode == "wait") { Pending.TrySetResult(); await Task.Delay(Timeout.Infinite, ct); }
            if (Mode == "unavailable") return Json(new { detail = "offline-marker" }, 503);
            string sse = ": keepalive\r\n\r\ndata: {\"type\":\"response.output_text.delta\",\"delta\":\"α\"}\r\n\r\n" +
                "event: response.output_text.delta\ndata: {\"type\":\"response.output_text.delta\",\ndata: \"delta\":\"β\"}\n\n";
            sse += Mode switch
            {
                "cut" => "",
                "incomplete" => "data: {\"type\":\"response.incomplete\"}\n\n",
                "failed" => "data: {\"type\":\"response.failed\",\"response\":{\"error\":" +
                    "{\"code\":\"subscription_sharing_usage_limit_exceeded\",\"message\":\"offline-marker\"}}}\n\n",
                _ => "data: {\"type\":\"response.completed\"}\n\n"
            };
            var result = new HttpResponseMessage(HttpStatusCode.OK)
                { Content = new StringContent(sse, Encoding.UTF8, "text/event-stream") };
            result.Headers.Add("x-request-id", "req_offline");
            return result;
        }
    }
}
