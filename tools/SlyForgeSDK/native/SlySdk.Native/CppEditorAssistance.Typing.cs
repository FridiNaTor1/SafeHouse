using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Rendering;

namespace SlySdk.Native;

internal sealed partial class CppEditorAssistance
{
    private readonly Stack<(TextDocument Document, TextAnchor Anchor, char Value)> closing = new();
    private void AttachTyping()
    {
        editor.TextArea.TextEntering += (_, e) =>
        {
            if (!e.Handled && active == null && e.Text.Length == 1 && TryPair(e.Text[0])) e.Handled = true;
        };
        editor.PreviewKeyDown += (_, e) =>
        {
            if (editor.IsReadOnly || currentPath() == null || Keyboard.Modifiers != ModifierKeys.None ||
                editor.SelectionLength > 0 || !HasCloser() || editor.CaretOffset == 0) return;
            int at = editor.CaretOffset;
            var doc = editor.Document;
            char left = doc.GetCharAt(at - 1);
            if (Mate(left) != doc.GetCharAt(at)) return;
            if (e.Key == Key.Back)
            {
                closing.Pop();
                doc.Remove(at - 1, 2);
                e.Handled = true;
            }
            else if (e.Key == Key.Enter && left == '{')
            {
                var line = doc.GetLineByOffset(at);
                var indent = new string(doc.GetText(line).TakeWhile(c => c is ' ' or '\t').ToArray());
                var newline = TextUtilities.GetNewLineFromDocument(doc, line.LineNumber);
                string body = newline + indent + editor.Options.IndentationString;
                doc.Insert(at, body + newline + indent);
                editor.CaretOffset = at + body.Length;
                e.Handled = true;
            }
        };
    }

    private static char Mate(char ch) => ch switch { '(' => ')', '[' => ']', '{' => '}', _ => '\0' };

    private bool HasCloser()
    {
        while (closing.TryPeek(out var entry))
        {
            if (entry.Document == editor.Document && !entry.Anchor.IsDeleted &&
                entry.Anchor.Offset < entry.Document.TextLength && entry.Document.GetCharAt(entry.Anchor.Offset) == entry.Value)
                return entry.Anchor.Offset == editor.CaretOffset;
            closing.Pop();
        }
        return false;
    }

    internal bool TryPair(char ch)
    {
        if (editor.IsReadOnly || editor.SelectionLength != 0 || currentPath() == null) return false;
        int offset = editor.CaretOffset;
        if (ch is '}' or ')' or ']' && HasCloser() && closing.Peek().Value == ch)
        {
            closing.Pop();
            editor.CaretOffset++;
            return true;
        }
        char right = Mate(ch);
        var doc = editor.Document;
        if (right == '\0' || !Index.InCode(offset) ||
            offset < doc.TextLength && !char.IsWhiteSpace(doc.GetCharAt(offset)) &&
                doc.GetCharAt(offset) is not (')' or ']' or '}' or ',' or ';')) return false;
        doc.Insert(offset, new string([ch, right]));
        var anchor = doc.CreateAnchor(offset + 1);
        anchor.MovementType = AnchorMovementType.AfterInsertion;
        if (closing.Count > 128) closing.Clear();
        closing.Push((doc, anchor, right));
        editor.CaretOffset = offset + 1;
        return true;
    }

    private sealed class CppMarks(CppEditorAssistance owner) : IBackgroundRenderer
    {
        public KnownLayer Layer => KnownLayer.Selection;
        private static readonly Pen Error = new(Brushes.Salmon, 1.4);
        private static readonly Pen Warning = new(Brushes.Gold, 1.4);
        private static readonly Pen PairEdge = new(Brushes.Turquoise, 1.2);
        private static readonly Brush Fill = new SolidColorBrush(Color.FromArgb(62, 33, 217, 201));

        public void Draw(TextView view, DrawingContext drawing)
        {
            if (!view.VisualLinesValid || owner.currentPath() == null || view.Document is not { TextLength: > 0 } doc) return;
            IEnumerable<Rect> Rects(int start, int count)
            {
                start = Math.Clamp(start, 0, doc.TextLength - 1);
                int length = Math.Clamp(count, 1, doc.TextLength - start);
                return BackgroundGeometryBuilder.GetRectsForSegment(view, new TextSegment { StartOffset = start, Length = length });
            }
            if (owner.Pair is { } pair)
            {
                foreach (var rect in Rects(pair.At, 1))
                    drawing.DrawRoundedRectangle(Fill, pair.Mate >= 0 ? PairEdge : Error, rect, 2, 2);
                if (pair.Mate >= 0)
                    foreach (var rect in Rects(pair.Mate, 1))
                        drawing.DrawRoundedRectangle(Fill, PairEdge, rect, 2, 2);
            }
            foreach (var issue in owner.Problems)
            {
                int start = issue.Start;
                if (issue.Length == 0 && start > 0 && (start == doc.TextLength || doc.GetCharAt(start) is '\n' or '\r')) start--;
                foreach (var rect in Rects(start, Math.Min(issue.Length, 200)))
                {
                    double y = rect.Bottom - 1;
                    var pen = issue.Severity == 1 ? Error : Warning;
                    double right = Math.Min(view.ActualWidth, Math.Max(rect.Left + 6, rect.Right));
                    for (double x = Math.Max(0, rect.Left); x < right; x += 5)
                    {
                        drawing.DrawLine(pen, new Point(x, y), new Point(x + 2.5, y - 2));
                        drawing.DrawLine(pen, new Point(x + 2.5, y - 2), new Point(x + 5, y));
                    }
                }
            }
        }
    }
}
