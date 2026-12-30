using System.Net;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// Standalone --responses fixture. No sign-in, session, project or network.
internal sealed partial class ChatGptPlanClient
{
    private sealed class OfflineOnly : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
            => throw new InvalidOperationException("Unexpected network request.");
    }

    private sealed class SplitStream(byte[] contents, int chunk) : MemoryStream(contents, writable: false)
    {
        public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken token = default) =>
            base.ReadAsync(buffer[..Math.Min(chunk, buffer.Length)], token);
    }

    internal static async Task VerifyResponsesAsync()
    {
        using var offline = new OfflineOnly();
        await using var parser = new ChatGptPlanClient(false, Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N")),
            offline, _ => throw new InvalidOperationException("Unexpected browser."));
        const string sse = "text/event-stream", json = "application/json";
        const string completed = "data: {\"type\":\"response.completed\"}\n\n";
        const string done = "data: [DONE]\n\n";
        const string marker = "sensitive-placeholder";
        static string Frame(object value) => "data: " + JsonSerializer.Serialize(value) + "\n\n";
        static string Full(params object[] entries) => Frame(new { type = "response.completed",
            response = new { status = "completed", output = entries } });
        static object Part(string text) => new { type = "output_text", text };
        static object Message(string text, string? phase = null) => new { type = "message", role = "assistant",
            phase, status = "completed", content = new[] { Part(text) } };
        static string Delta(string text, int index = 0, int part = 0) => Frame(new {
            type = "response.output_text.delta", output_index = index, content_index = part, delta = text });
        static string Final(string text, int index = 0, int part = 0) => Frame(new {
            type = "response.output_text.done", output_index = index, content_index = part, text });
        async Task<string> Read(string data, string media = sse, int chunk = 8192, CancellationToken ct = default, byte[]? raw = null)
        {
            using var response = new HttpResponseMessage(HttpStatusCode.OK)
                { Content = new StreamContent(new SplitStream(raw ?? Encoding.UTF8.GetBytes(data), chunk)) };
            response.Content.Headers.ContentType = new MediaTypeHeaderValue(media) { CharSet = "utf-8" };
            response.Headers.Add("x-request-id", "req_offline");
            return await parser.ReadCompletionAsync(response, ct);
        }

        static void Check(bool success, string scenario)
        {
            if (!success) throw new InvalidOperationException("Response transport check failed: " + scenario);
        }
        async Task Expect(string scenario, string data, string expected, string media = sse, int chunk = 8192)
        {
            try { Check(await Read(data, media, chunk) == expected, scenario); }
            catch (ChatGptPlanException) { throw new InvalidOperationException("Unexpected rejection: " + scenario); }
        }
        async Task<ChatGptPlanException> Reject(string scenario, string data, string media = sse, byte[]? raw = null)
        {
            try { _ = await Read(data, media, raw: raw); }
            catch (ChatGptPlanException ex)
            {
                Check(!ex.ToString().Contains(marker, StringComparison.Ordinal), "privacy " + scenario);
                return ex;
            }
            throw new InvalidOperationException("Unexpected acceptance: " + scenario);
        }

        var tool = new { type = "function_call_output", output = marker };
        var refusal = new { type = "refusal", refusal = marker };
        const string answer = "{\"revision\":\"xyz\",\"summary\":\"✓\",\"actions\":[]}";
        await Expect("complete only", Full(Message(answer)), answer);
        await Expect("legacy event transport", ": keepalive\r\n\r\ndata: {\"type\":\"response.output_text.delta\",\"delta\":\"α\"}\r\n\r\n" +
            "event: response.output_text.delta\ndata: {\"type\":\"response.output_text.delta\",\ndata: \"delta\":\"β\"}\n\n" + completed, "αβ");
        await Expect("final replaces deltas", Delta("x") + Final("xy") + Full(Message(answer)) + done, answer);
        await Expect("done repairs lost delta", Delta("ab") + Final("abc") + completed, "abc");
        await Expect("multiple done parts", Final("β", 1, 1) + Final("α", 1) + completed, "αβ");
        await Expect("replayed snapshots", Delta("α") + Final("α") + Final("α") + Full(Message("α")), "α");
        await Expect("content part", Frame(new { type = "response.content_part.done", part = Part(answer) }) + completed, answer);
        await Expect("output item", Frame(new { type = "response.output_item.done", item = Message(answer) }) + completed, answer);
        await Expect("full item replaces stale parts", Delta("x") + Delta(marker, 0, 1) +
            Frame(new { type = "response.output_item.done", item = Message(answer) }) + completed, answer);
        await Expect("item with several parts", Full(new { type = "message", role = "assistant",
            content = new[] { Part("{"), Part("}") } }), "{}");
        await Expect("non-text surrounding items", Full(new { type = "reasoning", summary = marker },
            new { type = "function_call", arguments = marker }, tool, Message(answer), tool), answer);
        await Expect("prefer final answer", Full(Message(marker), Message(marker, "commentary"), tool,
            Message(answer, "final_answer")), answer);
        await Expect("ignore tool frames", Frame(new { type = "response.output_item.done", output_index = 0, item = tool }) +
            Frame(new { type = "response.function_call_arguments.delta", delta = marker }) + Delta(answer, 1) + completed, answer);
        await Expect("unindexed tool frames", Frame(new { type = "response.output_item.done", item = tool }) +
            Delta(answer) + completed, answer);
        await Expect("interleaved parts", Delta("c", 2) + Delta("a", 1) + Delta("d", 2) + Delta("b", 1) + completed, "abcd");
        await Expect("item ids", Frame(new { type = "response.output_text.delta", item_id = "a", delta = "a" }) +
            Frame(new { type = "response.output_text.delta", item_id = "b", delta = "b" }) +
            Frame(new { type = "response.output_text.done", item_id = "a", text = "A" }) + completed, "Ab");
        await Expect("sparse terminal", Delta(answer) + Full(), answer);
        await Expect("message metadata only", Frame(new { type = "response.output_text.delta", item_id = "a", output_index=3, delta = answer }) +
            Full(new { type = "message", id = "a", role = "assistant", content = Array.Empty<object>() }), answer);
        await Expect("plain JSON", JsonSerializer.Serialize(new { status = "completed", output = new[] { tool as object, Message(answer) } }), answer, json);
        await Expect("aggregate JSON", JsonSerializer.Serialize(new { status = "completed", output_text = answer }), answer, json);
        await Expect("event type from SSE", "event: response.output_text.delta\ndata:{\"delta\":\"α\"}\n\n" +
            "event: response.completed\ndata: {\"response\":{\"status\":\"completed\"}}", "α", chunk: 1);
        await Expect("BOM, CRLF, comments, multiline UTF-8", "\uFEFF: keepalive\r\n\r\ndata: {\"type\":\"response.output_text.delta\",\r\n" +
            "data: \"delta\":\"αβ 🌊\"}\r\n\r\n" + completed.Replace("\n", "\r\n"), "αβ 🌊", chunk: 1);
        await Expect("bare CR", (Delta(answer) + completed).Replace('\n','\r'), answer);
        await Expect("EOF after complete frame", (Delta(answer) + completed).TrimEnd(), answer);
        await Expect("exact answer limit", Final(new string('x', 524288)) + completed, new string('x', 524288));

        await Reject("bare EOF", Delta(answer));
        await Reject("done marker is not completion", Final(answer) + done);
        await Reject("empty response", completed);
        await Reject("whitespace only", Full(Message(" \t")));
        await Reject("tool only", Full(tool));
        await Reject("non-assistant", Full(new { type = "message", role = "tool", content = new[] { Part(marker) } }));
        await Reject("commentary only", Full(Message(marker, "commentary")));
        await Reject("blocked delta", Frame(new { type = "response.output_item.added", output_index = 1, item = Message(marker, "commentary") }) +
            Delta(answer, 1) + completed);
        await Reject("item mix-up", Frame(new { type = "response.output_text.delta", item_id = "a", output_index = 0, delta = answer }) +
            Full(new { type = "message", id = "other", role = "assistant" }));
        await Reject("contradictory status", Delta(answer) + Frame(new { type = "response.completed",
            response = new { status = "completed", incomplete_details = new { reason = "max_output_tokens" } } }));
        await Reject("incomplete", Delta(answer) + Frame(new { type = "response.incomplete" }));
        await Reject("cancelled", Delta(answer) + Frame(new { type = "response.cancelled" }));
        await Reject("bad final status", Delta(answer) + Frame(new { type = "response.completed", response = new { status = "incomplete" } }));
        await Reject("incomplete item", Full(new { type = "message", role = "assistant", status = "incomplete", content = new[] { Part(answer) } }));
        await Reject("partial JSON", JsonSerializer.Serialize(new { status = "in_progress", output_text = answer }), json);
        await Reject("unconfirmed JSON", JsonSerializer.Serialize(new { output_text = answer }), json);
        await Reject("missing status in data", "{\"status\":null,\"output_text\":\"x\"}", json);
        await Reject("non-JSON body", answer, "text/html");
        await Reject("invalid UTF-8", "", raw: [0xff, 0xfd]);
        await Reject("truncated final", Delta(answer) + "data:{\"type\":\"response.completed\"");
        await Reject("conflicting event name", Delta(answer) + "event: response.incomplete\n" + completed);
        await Reject("negative index", Delta(answer, -1) + completed);
        await Reject("oversized answer", Delta("x") + Delta(new string('x', 524288)) + completed);
        await Reject("oversized snapshot", Full(Message(new string('x', 524289))));
        await Reject("oversized frame", "data:" + new string('x', 2 * 1024 * 1024) + "\n\n" + completed);
        var refused = await Reject("refusal after text", Delta(answer) + Frame(new { type = "response.refusal.delta", delta = marker }));
        Check(refused.Message == parser.Refused().Message, "explicit refusal");
        var filtered = await Reject("filter after text", Delta(answer) + Frame(new { type = "response.incomplete",
            response = new { status = "incomplete", incomplete_details = new { reason = "content_filter" } } }));
        Check(filtered.Message == parser.Refused().Message, "filtered response");
        await Reject("refusal part", Delta(answer) + Frame(new { type = "response.content_part.done", part = refusal }) + completed);
        await Reject("nested refusal", Delta(answer) + Full(Message(answer), new { type = "message", role = "assistant", content = new[] { refusal } }));
        var failed = await Reject("usage limit", Delta(answer) + Frame(new { type = "response.failed", response = new {
            error = new { code = "subscription_sharing_usage_limit_exceeded", message = marker } } }));
        Check(failed.UsageLimit && failed.HttpStatus == 200 && failed.RequestId == "req_offline", "existing failure metadata");
        using var cancel = new CancellationTokenSource();
        cancel.Cancel();
        try { _ = await Read(Full(Message(answer)), ct: cancel.Token); throw new InvalidOperationException("Ignored cancellation."); }
        catch (OperationCanceledException) when (cancel.IsCancellationRequested) { }
    }
}
