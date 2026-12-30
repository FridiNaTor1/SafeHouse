using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;

namespace SlySdk.Native;

internal sealed record ChatGptModel(string Slug, string DisplayName)
{
    public override string ToString() => DisplayName;
}

// The message is safe for the editor. Raw HTTP content and original exceptions
// can contain private text, authorization parameters or credentials.
internal sealed class ChatGptPlanException(string message) : Exception(message)
{
    internal int? HttpStatus { get; init; }
    internal string? ErrorCode { get; init; }
    internal string? Parameter { get; init; }
    internal string? RequestId { get; init; }
    internal string? BodyShape { get; init; }
    internal bool UsageLimit => ErrorCode == "subscription_sharing_usage_limit_exceeded" || HttpStatus == 429;
}

// One active account per editor. Session material stays in process memory.
// https://developers.openai.com/siwc/token-sharing-open-source
internal sealed partial class ChatGptPlanClient : IDisposable, IAsyncDisposable
{
    internal const string UsageUrl = "https://chatgpt.com/settings/usage";
    private const string Issuer = "https://auth.openai.com";
    private const string Resource = "https://api.openai.com/v1";
    private readonly bool dutch;
    private readonly string directory;
    private readonly Action<Uri> openBrowser;
    private readonly HttpClient http;
    private readonly object sync = new();
    private readonly SemaphoreSlim operation = new(1, 1);
    private CancellationTokenSource? active;
    private Task<bool>? disconnecting;
    private bool disposed;
    private volatile Preferences? preferences;
    private volatile Session? session;

    // Avoid record types for credentials. Their generated ToString would expose secrets.
    private sealed class Grant(string access, string? refresh, DateTimeOffset expires, bool plan)
    {
        internal readonly string Access = access;
        internal readonly string? Refresh = refresh;
        internal readonly DateTimeOffset Expires = expires;
        internal readonly bool Plan = plan;
    }

    private sealed class Session(Registration account, Grant grant, ChatGptModel[] models)
    {
        internal readonly Registration Account = account;
        internal volatile Grant Grant = grant;
        internal readonly IReadOnlyList<ChatGptModel> Models = Array.AsReadOnly(models);
        internal volatile string Model = models.FirstOrDefault()?.Slug ?? "";
    }

    internal ChatGptPlanClient(bool dutch) : this(dutch, PreferenceDirectory(),
        new SocketsHttpHandler
        {
            AllowAutoRedirect = false,
            UseCookies = false,
            ConnectTimeout = TimeSpan.FromSeconds(10),
            PooledConnectionLifetime = TimeSpan.FromMinutes(5)
        },
        uri =>
        {
            using var browser = Process.Start(new ProcessStartInfo(uri.AbsoluteUri) { UseShellExecute = true });
        }) { }

    // Only the transport and browser handoff are substituted in offline tests.
    internal ChatGptPlanClient(bool dutch, string directory, HttpMessageHandler handler, Action<Uri> openBrowser)
    {
        this.dutch = dutch;
        this.directory = directory;
        this.openBrowser = openBrowser;
        http = new HttpClient(handler) { Timeout = Timeout.InfiniteTimeSpan };
        try { preferences = ReadPreferences(); }
        catch (Exception) { /* Connect reports unreadable preferences before sign-in. */ }
    }

    internal bool IsConnected => session is not null;
    internal bool CanUsePlan => session?.Grant.Plan == true;
    internal string AccountLabel => session?.Account.Label ?? "";
    internal IReadOnlyList<string> Accounts => preferences?.Accounts.Select(a => a.Label).ToArray() ?? [];
    internal IReadOnlyList<ChatGptModel> Models => session?.Models ?? [];
    internal bool ShowWelcome => session is { Grant.Plan: true } current &&
        preferences?.Accounts.Any(a => a.ClientId == current.Account.ClientId && !a.Welcomed) == true;

    internal string Model
    {
        get => session?.Model ?? "";
        set
        {
            var current = session;
            if (current is null || !current.Models.Any(m => m.Slug == value))
                throw Problem("Kies een model uit de lijst.", "Choose a model from the list.");
            current.Model = value;
        }
    }

    // A null selection explicitly registers a new account/workspace. Reconsent
    // is a separate, user-initiated action, never an automatic retry.
    internal Task ConnectAsync(string? account = null, CancellationToken cancellationToken = default) =>
        RunAsync(ct => SignInAsync(account, false, ct), TimeSpan.FromMinutes(12), cancellationToken);

    internal Task EnablePlanAsync(CancellationToken cancellationToken = default) =>
        RunAsync(ct => SignInAsync(session?.Account.Label ?? throw SignInRequired(), true, ct),
            TimeSpan.FromMinutes(12), cancellationToken);

    internal Task<string> GenerateAsync(string instructions, string request, CancellationToken cancellationToken = default) =>
        RunAsync(async ct =>
        {
            if (string.IsNullOrWhiteSpace(request) || string.IsNullOrWhiteSpace(instructions))
                throw Problem("Geef een opdracht in.", "Enter a request.");
            var current = session ?? throw SignInRequired();
            if (!current.Grant.Plan) throw PlanRequired();
            string selected = current.Model;
            if (current.Grant.Expires <= DateTimeOffset.UtcNow.AddMinutes(2))
                await RefreshAsync(current, ct).ConfigureAwait(false);
            if (!current.Grant.Plan) throw PlanRequired();
            ct.ThrowIfCancellationRequested();
            return await CompleteAsync(current.Grant, selected, instructions, request, ct).ConfigureAwait(false);
        }, TimeSpan.FromMinutes(4), cancellationToken);

    // Reject overlapping UI actions. In particular, never queue a request that
    // could run later with a different account or rotate the same grant twice.
    private async Task<T> RunAsync<T>(Func<CancellationToken, Task<T>> work, TimeSpan limit, CancellationToken caller)
    {
        using var cancel = CancellationTokenSource.CreateLinkedTokenSource(caller);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancel.Token);
        timeout.CancelAfter(limit);
        lock (sync)
        {
            if (disposed || disconnecting is { IsCompleted: false } || !operation.Wait(0))
                throw Problem("Wacht tot de huidige actie klaar is.", "Wait for the current action to finish.");
            active = cancel;
        }
        try
        {
            timeout.Token.ThrowIfCancellationRequested();
            return await work(timeout.Token).ConfigureAwait(false);
        }
        catch (ChatGptPlanException) { throw; }
        catch (OperationCanceledException) when (cancel.IsCancellationRequested)
        {
            throw new OperationCanceledException(cancel.Token);
        }
        catch (OperationCanceledException)
        {
            throw Problem("De tijdslimiet is bereikt. Probeer het opnieuw.", "The operation timed out. Try again.");
        }
        catch (Exception e) when (e is HttpRequestException or IOException or System.Net.Sockets.SocketException)
        {
            throw Problem("De verbinding met ChatGPT is onderbroken. Controleer je netwerk.",
                "The ChatGPT connection was interrupted. Check your network.");
        }
        catch (Exception)
        {
            throw Problem("Studio kon het antwoord van ChatGPT niet verifiëren.",
                "Studio could not verify the ChatGPT response.");
        }
        finally
        {
            lock (sync)
            {
                active = null;
                operation.Release();
            }
        }
    }

    internal void Cancel()
    {
        lock (sync) active?.Cancel();
    }

    // Returns false if local credentials were dropped but server-side
    // revocation was not confirmed. The UI can then link to ChatGPT settings.
    internal Task<bool> DisconnectAsync()
    {
        lock (sync)
        {
            if (disconnecting is { IsCompleted: false }) return disconnecting;
            active?.Cancel();
            return disconnecting = EndSessionAsync();
        }
    }

    private async Task<bool> EndSessionAsync()
    {
        await operation.WaitAsync().ConfigureAwait(false);
        try
        {
            var previous = session;
            session = null;
            return previous is null || await RevokeAsync(previous.Account.ClientId, previous.Grant.Refresh)
                .ConfigureAwait(false);
        }
        finally { operation.Release(); }
    }

    // Prefer awaiting DisconnectAsync before closing the window so a failed
    // revocation can be shown. Dispose also starts bounded best-effort cleanup.
    public void Dispose() => _ = DisposeAsync();

    public async ValueTask DisposeAsync()
    {
        lock (sync) disposed = true;
        await DisconnectAsync().ConfigureAwait(false);
        http.Dispose();
    }

    private string T(string nl, string en) => dutch ? nl : en;
    private ChatGptPlanException Problem(string nl, string en) => new(T(nl, en));
    private ChatGptPlanException InvalidIdentity() => Problem(
        "De ChatGPT-aanmelding kon niet worden bevestigd. Meld je opnieuw aan met het gekozen account.",
        "ChatGPT sign-in could not be verified. Sign in again with the selected account.");
    private ChatGptPlanException SignInRequired() =>
        Problem("Meld je opnieuw aan bij ChatGPT.", "Sign in to ChatGPT again.");
    private ChatGptPlanException PlanRequired() => Problem(
        "Geef eerst toestemming om je ChatGPT-abonnement te gebruiken.",
        "Allow access to your ChatGPT plan first.");
}
