using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace SlySdk.Native;

internal sealed partial class ChatGptPlanClient
{
    private const int ResponseLimit = 16 * 1024 * 1024;
    private const int EventLimit = 2 * 1024 * 1024;
    private const int AnswerLimit = 524288;

    private ChatGptPlanException Incomplete() => Problem(
        "ChatGPT heeft het antwoord niet afgerond. Er is niets toegepast.",
        "ChatGPT did not finish the response. No changes were applied.");
    private ChatGptPlanException Refused() => Problem(
        "ChatGPT heeft de opdracht geweigerd. Er is niets toegepast.",
        "ChatGPT declined the request. No changes were applied.");
    private ChatGptPlanException TooLarge() => Problem(
        "Het antwoord is te groot voor Studio. Vraag om een kleinere wijziging.",
        "The response is too large for Studio. Ask for a smaller change.");
    private ChatGptPlanException NoText() => Problem(
        "Het antwoord bevat geen definitieve tekst van de assistent. Er is niets toegepast.",
        "The response contains no final assistant text. No changes were applied.");

    // A snapshot supersedes the deltas for that exact part. Never mix tool
    // arguments, tool results, reasoning, or commentary into a proposed edit.
    private sealed class ResponseText(ChatGptPlanClient owner, HttpResponseMessage response)
    {
        private sealed class Message
        {
            internal bool Excluded, Final;
            internal string? Id;
            internal readonly SortedDictionary<int, StringBuilder> Parts = [];
        }

        private readonly SortedDictionary<int, Message> messages = [];
        private readonly Dictionary<string, int> items = new(StringComparer.Ordinal);
        private int length, nextIndex;

        private int Index(JsonElement e, string key, int fallback = 0)
        {
            if (!e.TryGetProperty(key, out var value)) return fallback;
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetInt32(out int n) || n < 0)
                throw owner.Incomplete();
            return n;
        }

        private Message GetMessage(JsonElement e, JsonElement item = default)
        {
            var id = Text(e, "item_id") ?? Text(item, "id");
            int index = Index(e, "output_index", -1);
            if (id != null && items.TryGetValue(id, out int seen))
            {
                if (index >= 0 && index != seen) throw owner.Incomplete();
                index = seen;
            }
            // Some compact frames identify only the item, or supply its ID
            // for the first time in the full snapshot following the deltas.
            if (index < 0) index = id == null ? 0 : messages.Count == 1 && items.Count == 0
                ? messages.Keys.First() : nextIndex;
            if (index == int.MaxValue) throw owner.Incomplete();
            nextIndex = Math.Max(nextIndex, index + 1);
            if (!messages.TryGetValue(index, out var message)) messages[index] = message = new();
            if (id != null)
            {
                if (message.Id != null && message.Id != id) throw owner.Incomplete();
                message.Id = id;
                items[id] = index;
            }
            return message;
        }

        private void Put(Message message, int index, string? value, bool append = false)
        {
            if (message.Excluded) return;
            if (value == null) throw owner.Incomplete();
            if (!message.Parts.TryGetValue(index, out var part)) message.Parts[index] = part = new();
            if (!append) { length -= part.Length; part.Clear(); }
            if (value.Length > AnswerLimit - length) throw owner.TooLarge();
            part.Append(value);
            length += value.Length;
        }

        private void CheckStatus(JsonElement value, bool required)
        {
            if (value.ValueKind != JsonValueKind.Object) throw owner.Incomplete();
            string? status = Text(value, "status");
            if (status == "failed" || (value.TryGetProperty("error", out var error) && error.ValueKind != JsonValueKind.Null))
                throw owner.ApiProblem(response, value);
            if (value.TryGetProperty("incomplete_details", out var details) && details.ValueKind != JsonValueKind.Null)
                throw Text(details, "reason") switch {
                    "content_filter" => owner.Refused(),
                    "max_output_tokens" => owner.Problem(
                        "De antwoordlimiet is bereikt. Vraag om een kleinere wijziging.",
                        "The reply reached its length limit. Ask for a smaller change."),
                    _ => owner.Incomplete()
                };
            if ((required || value.TryGetProperty("status", out _)) && status != "completed")
                throw owner.Incomplete();
        }

        private void Content(Message message, int index, JsonElement part, bool done)
        {
            if (Text(part, "type") == "refusal") throw owner.Refused();
            if (done && Text(part, "type") == "output_text") Put(message, index, Text(part, "text"));
        }

        private void Item(Message message, JsonElement item, bool done)
        {
            if (Text(item, "type") == "refusal") throw owner.Refused();
            if (Text(item, "type") != "message" || (item.TryGetProperty("role", out _) && Text(item, "role") != "assistant"))
            {
                message.Excluded = true;
                return;
            }
            if (item.TryGetProperty("refusal", out var refusal) && refusal.ValueKind != JsonValueKind.Null)
                throw owner.Refused();
            if (done) CheckStatus(item, false);
            if (Text(item, "phase") is string phase)
            {
                message.Excluded = phase == "commentary";
                message.Final = phase == "final_answer";
            }
            if (!item.TryGetProperty("content", out var content)) return;
            if (content.ValueKind != JsonValueKind.Array) throw owner.Incomplete();
            if (done && content.GetArrayLength() > 0 && message.Parts.Count != 0)
            {
                foreach (var old in message.Parts.Values) length -= old.Length;
                message.Parts.Clear();
            }
            int index = 0;
            foreach (var part in content.EnumerateArray()) Content(message, index++, part, done);
        }

        private string? Render()
        {
            bool final = messages.Values.Any(m => m.Final && !m.Excluded);
            var result = new StringBuilder(length);
            foreach (var message in messages.Values)
                if (!message.Excluded && (!final || message.Final))
                    foreach (var part in message.Parts.Values) result.Append(part);
            string text = result.ToString();
            return string.IsNullOrWhiteSpace(text) ? null : text;
        }

        private string Finish(JsonElement result, bool requireStatus)
        {
            CheckStatus(result, requireStatus);
            if (result.TryGetProperty("refusal", out var refusal) && refusal.ValueKind != JsonValueKind.Null)
                throw owner.Refused();

            // A completed response can contain the only copy of the message.
            // Check every part for a refusal before returning any earlier text.
            if (result.TryGetProperty("output", out var output))
            {
                if (output.ValueKind != JsonValueKind.Array) throw owner.Incomplete();
                var complete = new ResponseText(owner, response);
                int index = 0;
                foreach (var item in output.EnumerateArray())
                {
                    if (Text(item, "type") is "message" or "refusal")
                    {
                        var message = new Message();
                        complete.messages.Add(index, message);
                        complete.Item(message, item, true);
                        // A slim completion sometimes has just the message
                        // metadata. Recover only its matching assistant parts.
                        var id = Text(item, "id");
                        int key = id != null && items.TryGetValue(id, out int seen) ? seen : index;
                        if (!message.Excluded && message.Parts.Count == 0 &&
                            messages.TryGetValue(key, out var prior) && !prior.Excluded &&
                            (id == null || prior.Id == null || id == prior.Id))
                        {
                            foreach (var (part, value) in prior.Parts)
                                complete.Put(message, part, value.ToString());
                        }
                    }
                    ++index;
                }
                if (complete.messages.Count > 0) return complete.Render() ?? throw owner.NoText();
            }
            if (Text(result, "output_text") is { } text && !string.IsNullOrWhiteSpace(text))
                return text.Length <= AnswerLimit ? text : throw owner.TooLarge();
            return Render() ?? throw owner.NoText();
        }

        internal string? Read(JsonElement e, string? eventName, bool json)
        {
            if (e.ValueKind != JsonValueKind.Object) throw owner.Incomplete();
            string? type = Text(e, "type");
            if (eventName is not (null or "" or "message") && type != null && type != eventName)
                throw owner.Incomplete();
            type ??= eventName;
            switch (type)
            {
                case "response.output_text.delta":
                    Put(GetMessage(e), Index(e, "content_index"), Text(e, "delta"), append: true);
                    break;
                case "response.output_text.done":
                    Put(GetMessage(e), Index(e, "content_index"), Text(e, "text"));
                    break;
                case "response.content_part.added":
                case "response.content_part.done":
                    if (!e.TryGetProperty("part", out var part)) throw owner.Incomplete();
                    Content(GetMessage(e), Index(e, "content_index"), part, type == "response.content_part.done");
                    break;
                case "response.output_item.added":
                case "response.output_item.done":
                    if (!e.TryGetProperty("item", out var item)) throw owner.Incomplete();
                    // A tool without an identity must not occupy the default
                    // output slot used by unindexed text deltas.
                    if (Text(item, "type") is not ("message" or "refusal") &&
                        !e.TryGetProperty("output_index", out _) && Text(e, "item_id") == null && Text(item, "id") == null)
                        break;
                    Item(GetMessage(e, item), item, type == "response.output_item.done");
                    break;
                case "response.failed":
                case "error":
                    throw owner.ApiProblem(response, e.TryGetProperty("response", out var failed) ? failed : e);
                case "response.refusal.delta":
                case "response.refusal.done":
                    throw owner.Refused();
                case "response.incomplete":
                    CheckStatus(e.TryGetProperty("response", out var partial) ? partial : e, false);
                    throw owner.Incomplete();
                case "response.cancelled":
                case "response.canceled":
                    throw owner.Incomplete();
                case "response.completed":
                    return Finish(e.TryGetProperty("response", out var result) ? result : e, false);
                default:
                    if (json) return Finish(e, true);
                    break;
            }
            return null;
        }
    }

    private async Task<string> ReadCompletionAsync(HttpResponseMessage response, CancellationToken ct)
    {
        string? media = response.Content.Headers.ContentType?.MediaType;
        bool json = string.Equals(media, "application/json", StringComparison.OrdinalIgnoreCase);
        if (!json && !string.Equals(media, "text/event-stream", StringComparison.OrdinalIgnoreCase))
            throw Incomplete();
        using var body = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
        using var reader = new StreamReader(body, new UTF8Encoding(false, true), detectEncodingFromByteOrderMarks: false);
        var text = new ResponseText(this, response);
        var line = new StringBuilder();
        var data = new StringBuilder();
        string? eventName = null;

        string? Dispatch()
        {
            ct.ThrowIfCancellationRequested();
            string message = data.ToString();
            data.Clear();
            string? name = eventName;
            eventName = null;
            if (string.IsNullOrWhiteSpace(message)) return null;
            if (message.Trim() == "[DONE]") throw Incomplete();
            try
            {
                using var item = JsonDocument.Parse(message);
                return text.Read(item.RootElement, name, json);
            }
            catch (Exception problem) when (problem is JsonException or InvalidOperationException)
            {
                throw Incomplete();
            }
        }

        string? EndLine()
        {
            if (line.Length == 0) return Dispatch();
            string field = line.ToString();
            line.Clear();
            if (field.StartsWith("data:", StringComparison.Ordinal))
            {
                data.Append(field.AsSpan(field.Length > 5 && field[5] == ' ' ? 6 : 5)).Append('\n');
            }
            else if (field.StartsWith("event:", StringComparison.Ordinal)) eventName = field[6..].Trim();
            return null;
        }

        char[] buffer = new char[8192];
        int total = 0;
        bool afterCr = false;
        while (true)
        {
            int read;
            try { read = await reader.ReadAsync(buffer.AsMemory(), ct).ConfigureAwait(false); }
            catch (DecoderFallbackException) { throw Incomplete(); }
            if (read == 0)
            {
                // A complete last frame can lack the trailing empty line.
                // Neither a bare EOF nor [DONE] substitutes for completion.
                if (!json && line.Length > 0) _ = EndLine();
                return Dispatch() ?? throw Incomplete();
            }
            int first = total == 0 && buffer[0] == '\uFEFF' ? 1 : 0;
            total += read;
            if (total > ResponseLimit) throw TooLarge();
            for (int i = first; i < read; i++)
            {
                char c = buffer[i];
                if (!json)
                {
                    bool skip = afterCr && c == '\n';
                    afterCr = c == '\r';
                    if (skip) continue;
                    if (c is '\r' or '\n')
                    {
                        if (EndLine() is { } answer) return answer;
                        continue;
                    }
                }
                if (line.Length + data.Length >= EventLimit) throw TooLarge();
                (json ? data : line).Append(c);
            }
        }
    }
}
