using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace SlySdk.Native;

internal sealed partial class ChatGptPlanClient
{
    private static string? Text(JsonElement obj, string key) =>
        obj.ValueKind == JsonValueKind.Object && obj.TryGetProperty(key, out var item) &&
        item.ValueKind == JsonValueKind.String ? item.GetString() : null;

    private async Task<JsonDocument> JsonAsync(HttpRequestMessage request, CancellationToken ct)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead,
            timeout.Token).ConfigureAwait(false);
        if (response.StatusCode != HttpStatusCode.OK)
            throw await HttpProblemAsync(response, timeout.Token).ConfigureAwait(false);
        await response.Content.LoadIntoBufferAsync(2 * 1024 * 1024, timeout.Token).ConfigureAwait(false);
        return JsonDocument.Parse(await response.Content.ReadAsByteArrayAsync(timeout.Token).ConfigureAwait(false));
    }

    private async Task<ChatGptModel[]> GetModelsAsync(Grant grant, CancellationToken ct)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, Resource + "/models");
        request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", grant.Access);
        using var document = await JsonAsync(request, ct).ConfigureAwait(false);
        var models = new List<ChatGptModel>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        if (document.RootElement.TryGetProperty("models", out var entries) && entries.ValueKind == JsonValueKind.Array)
        {
            foreach (var item in entries.EnumerateArray())
            {
                string? slug = Text(item, "slug");
                string? name = Text(item, "display_name");
                if (Text(item, "visibility") != "list" || string.IsNullOrWhiteSpace(slug) ||
                    string.IsNullOrWhiteSpace(name) || slug.Length > 256 || name.Length > 256 ||
                    name.Any(char.IsControl) || slug.Any(char.IsControl) || !seen.Add(slug)) continue;
                models.Add(new ChatGptModel(slug, name));
            }
        }
        if (models.Count == 0)
            throw Problem("Voor dit ChatGPT-account zijn geen modellen beschikbaar.",
                "No models are available for this ChatGPT account.");
        return [.. models];
    }

    private async Task<string> CompleteAsync(Grant grant, string model, string instructions, string user,
        CancellationToken ct)
    {
        // Each request is independent and only includes the text explicitly
        // supplied by the editor. Never retry a potentially billable POST.
        using var request = new HttpRequestMessage(HttpMethod.Post, Resource + "/responses")
        {
            Content = JsonContent.Create(new
            {
                model,
                instructions,
                input = new[] { new { role = "user", content = user } },
                store = false,
                stream = true
            })
        };
        request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", grant.Access);
        request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("text/event-stream"));
        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct)
            .ConfigureAwait(false);
        if (response.StatusCode != HttpStatusCode.OK)
            throw await HttpProblemAsync(response, ct).ConfigureAwait(false);
        return await ReadCompletionAsync(response, ct).ConfigureAwait(false);
    }

    private async Task<ChatGptPlanException> HttpProblemAsync(HttpResponseMessage response, CancellationToken ct)
    {
        try
        {
            await response.Content.LoadIntoBufferAsync(65536, ct).ConfigureAwait(false);
            using var doc = JsonDocument.Parse(await response.Content.ReadAsByteArrayAsync(ct).ConfigureAwait(false));
            return ApiProblem(response, doc.RootElement);
        }
        catch (Exception e) when (e is JsonException or HttpRequestException or IOException)
        {
            return ApiProblem(response, default);
        }
    }

    private ChatGptPlanException ApiProblem(HttpResponseMessage response, JsonElement body)
    {
        static string? Identifier(string? value) => value is { Length: > 0 and <= 128 } &&
            value.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-' or '.' or '[' or ']') ? value : null;

        var error = body;
        string shape = body.ValueKind == JsonValueKind.Undefined ? "unknown" : "other";
        if (body.ValueKind == JsonValueKind.Object)
        {
            if (body.TryGetProperty("error", out var nested))
            {
                shape = nested.ValueKind == JsonValueKind.Object ? "error.object" : "error";
                error = nested;
            }
            else shape = body.TryGetProperty("detail", out _) ? "detail" : "object";
        }
        string? code = Identifier(error.ValueKind == JsonValueKind.String ? error.GetString() : Text(error, "code"));
        int status = (int)response.StatusCode;
        string message = code switch
        {
            "invalid_grant" or "invalid_refresh_token" or "token_expired" or "refresh_token_expired" or
                "refresh_token_invalidated" or "refresh_token_reused" or "subscription_sharing_invalid_user"
                    => SignInRequired().Message,
            "invalid_client" => T("ChatGPT herkent deze registratie niet. Controleer het gekozen account.",
                "ChatGPT did not recognize this registration. Check the selected account."),
            "subscription_sharing_user_not_eligible" => T(
                "Dit account of deze werkruimte staat gebruik van het ChatGPT-abonnement in Studio niet toe.",
                "This account or workspace does not allow ChatGPT plan usage in Studio."),
            _ when status == 429 || code == "subscription_sharing_usage_limit_exceeded" => T(
                    "De limiet voor je abonnement of deze app is bereikt. Bekijk je verbruik in ChatGPT.",
                    "Your plan or this app has reached its limit. Review usage in ChatGPT."),
            "subscription_sharing_unsupported_capability" or "subscription_sharing_route_not_supported" => T(
                "Deze aanvraag wordt niet ondersteund met je ChatGPT-abonnement.",
                "This request is unsupported with your ChatGPT plan."),
            "chatpass_v2_scope_not_authorized" or "chatpass_v2_invalid_authorization_context" => PlanRequired().Message,
            "subscription_sharing_user_unavailable" or "subscription_sharing_usage_unavailable" => T(
                "ChatGPT kan je abonnement tijdelijk niet controleren. Probeer het later opnieuw.",
                "ChatGPT temporarily cannot verify your plan. Try again later."),
            _ when status == 401 => SignInRequired().Message,
            _ when status == 403 => T("ChatGPT heeft deze aanvraag geweigerd. Controleer je account en toegangsrechten.",
                "ChatGPT denied this request. Check your account and permissions."),
            _ when status >= 500 => T("ChatGPT is tijdelijk niet beschikbaar. Probeer het later opnieuw.",
                "ChatGPT is temporarily unavailable. Try again later."),
            _ => T("ChatGPT kon de aanvraag niet verwerken.", "ChatGPT could not process the request.")
        };
        return new ChatGptPlanException(message)
        {
            HttpStatus = status, ErrorCode = code, BodyShape = shape, Parameter = Identifier(Text(error, "param")),
            RequestId = response.Headers.TryGetValues("x-request-id", out var ids) ? Identifier(ids.FirstOrDefault()) : null
        };
    }
}
