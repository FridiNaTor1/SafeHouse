using System.IO;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class ExplorerClassWindow : Window
{
    internal ExplorerClassWindow() => InitializeComponent();
}

public partial class MainWindow
{
    // C++20 keywords, special identifiers and names in the generated class.
    private static readonly HashSet<string> ReservedClassNames = new(StringComparer.Ordinal)
    {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
        "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept",
        "const", "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await", "co_return",
        "co_yield", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum",
        "explicit", "export", "extern", "false", "final", "float", "for", "friend", "goto", "if",
        "import", "inline", "int", "long", "module", "mutable", "namespace", "new", "noexcept", "not",
        "not_eq", "nullptr", "operator", "or", "or_eq", "override", "private", "protected", "public",
        "register", "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static",
        "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local", "throw",
        "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void",
        "volatile", "wchar_t", "while", "xor", "xor_eq", "main", "sly", "std", "update", "elapsed", "elapsed_"
    };

    private sealed record ExplorerClassFiles(string Name)
    {
        internal string Header => $"include/{Name}.hpp";
        internal string Source => $"src/{Name}.cpp";
    }

    private string? ExplorerClassProblem(ExplorerClassFiles files, ProjectArchive archive, GuestWorkspace workspace)
    {
        var name = files.Name;
        if (name.Length is < 1 or > 64 || !char.IsAsciiLetter(name[0]) ||
            !name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))
            return T("Begin met een letter. Gebruik maximaal 64 tekens uit A-Z, a-z, 0-9 en _.",
                "Start with a letter. Use up to 64 characters from A-Z, a-z, 0-9 and _.");
        if (ReservedClassNames.Contains(name) || name.Contains("__") || name.StartsWith("SLY_", StringComparison.Ordinal))
            return T("Deze naam is gereserveerd. Kies een andere klassenaam.",
                "This name is reserved. Choose another class name.");
        foreach (var path in new[] { files.Header, files.Source })
        {
            try { ProjectArchive.ValidatePath(path); }
            catch (InvalidDataException)
            {
                return T("Windows reserveert deze bestandsnaam.", "Windows reserves this file name.");
            }
            if (archive.Entries.Keys.Contains(path, StringComparer.OrdinalIgnoreCase) || Path.Exists(workspace.Safe(path)))
                return T($"{path} bestaat al. Kies een andere naam.", $"{path} already exists. Choose another name.");
        }
        if (archive.Entries.Keys.Count(GuestWorkspace.Source) + 2 > 127)
            return T("Je project heeft geen ruimte meer voor twee bronbestanden.",
                "Your project has no space left for two source files.");
        return null;
    }

    private void NewExplorerClass()
    {
        if (!IsGuestProject || project is not { } archive || guestWorkspace is not { } workspace) return;
        var main = GuestWorkspace.MainSource(archive);
        bool cEntry = main == GuestWorkspace.CMain;
        var argument = Regex.Match(archive.ReadText(main),
            @"\bvoid\s+sly_mod_update\s*\(\s*float\s+([a-zA-Z_]\w*)\s*\)").Groups[1].Value;
        if (argument.Length == 0) argument = "seconds";

        var dialog = new ExplorerClassWindow
        {
            Owner = this, Title = T("Nieuwe C++-klasse", "New C++ class"),
            Width = Math.Clamp(ActualWidth - 32, 340, 512),
            MaxHeight = Math.Max(264, Math.Min(ActualHeight, SystemParameters.WorkArea.Height) - 32)
        };
        dialog.NameLabel.Text = T("Klassenaam", "Class name");
        dialog.FilesLabel.Text = T("Nieuwe bestanden bij het opslaan", "Files added on save");
        dialog.UsageLabel.Text = T($"Voorbeeld voor {main}", $"Example for {main}");
        dialog.Hint.Text = T("Voeg je spellogica toe aan update(). Koppel de klasse zelf met dit voorbeeld. Je code en rechten blijven ongewijzigd.",
            "Add your game logic to update(). Use this example to connect the class yourself. Existing code and permissions stay unchanged.");
        dialog.Cancel.Content = T("_Annuleren", "C_ancel");
        dialog.Create.Content = T("_Klasse maken", "_Create class");
        dialog.Loaded += (_, _) => { dialog.ClassName.Focus(); dialog.ClassName.SelectAll(); };
        dialog.ClassName.TextChanged += (_, _) => Preview();
        dialog.ClassName.Text = "PulseTimer";
        dialog.Create.Click += (_, _) =>
        {
            var files = Preview();
            if (files is null) return;
            try
            {
                workspace.CheckDisk();
                AddExplorerClassFiles(archive, files, cEntry, dialog.Usage.Text);
                dialog.DialogResult = true;
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
            {
                Feedback(T("Controleer of de projectmap extern gewijzigd is.",
                    "Check for external changes to the project folder.") + " " + error.Message);
            }
        };
        if (dialog.ShowDialog() != true) return;

        var created = new ExplorerClassFiles(dialog.ClassName.Text);
        modified = true;
        ResetOverviewActivity();
        ExplorerSearch.Clear();
        BrowserQuery.Clear();
        UpdateTree();
        OpenText(created.Source);
        FilterRows();
        CodeEditor.Focus();
        Log(T($"{created.Name} toegevoegd. Zie {created.Source} voor de koppeling met {main}.",
            $"Added {created.Name}. See {created.Source} for the example in {main}."));

        ExplorerClassFiles? Preview()
        {
            var files = new ExplorerClassFiles(dialog.ClassName.Text);
            string? problem;
            try
            {
                problem = archive != project || workspace != guestWorkspace
                    ? T("Het project is gewijzigd.", "The active project changed.")
                    : ExplorerClassProblem(files, archive, workspace);
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
            {
                problem = T("Kan de projectmap niet controleren. Open het project opnieuw.",
                    "Unable to check the project folder. Reopen this project.");
            }
            Feedback(problem);
            var name = files.Name;
            bool show = name.Length is > 0 and <= 64 && name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');
            dialog.HeaderFile.Text = show ? files.Header : "—";
            dialog.SourceFile.Text = show ? files.Source : "—";
            var top = cEntry ? $"void update{name}(float seconds);" : $"#include \"{name}.hpp\"";
            var instance = "my" + name == argument ? "timer" : "my" + name;
            var use = cEntry ? $"update{name}({argument});" : $"static ::{name} {instance};\n{instance}.update({argument});";
            dialog.Usage.Text = problem == null
                ? $"// {T("Bovenaan", "At the top")}\n{top}\n\n// {T("In", "Inside")} sly_mod_update(float {argument})\n{use}"
                : T("// Kies een geldige naam om het voorbeeld te zien.", "// Enter a valid name to preview the example.");
            return problem == null ? files : null;
        }

        void Feedback(string? problem)
        {
            dialog.Feedback.Text = problem ?? T("De methode update() houdt de verstreken tijd bij.",
                "The update() method tracks elapsed time.");
            dialog.Feedback.Foreground = (Brush)FindResource(problem == null ? "Muted" : "Warning");
            dialog.Create.IsEnabled = problem == null;
        }
    }

    private void AddExplorerClassFiles(ProjectArchive archive, ExplorerClassFiles files, bool cEntry, string example)
    {
        var name = files.Name;
        var header = $$"""
            #pragma once

            class {{name}} {
            public:
                /// {{T("Geef per frame de tijd sinds het vorige frame door in seconden.", "Pass the time since the previous frame in seconds.")}}
                void update(float seconds) noexcept;
                float elapsed() const noexcept { return elapsed_; }

            private:
                float elapsed_ = 0.0f;
            };
            """;
        var source = $$"""
            #include "{{name}}.hpp"

            void {{name}}::update(float seconds) noexcept {
                if (seconds > 0.0f) elapsed_ += seconds;
                // {{T("Voeg hier je spellogica toe.", "Add your game logic here.")}}
            }
            """;
        if (cEntry)
            source += "\n\n" + $$"""
                extern "C" void update{{name}}(float seconds) {
                    static ::{{name}} instance;
                    instance.update(seconds);
                }
                """;
        source += "\n\n// " + T("Voorbeeld voor ", "Example for ") + GuestWorkspace.MainSource(archive) + "\n"
            + string.Join("\n", example.ReplaceLineEndings("\n").Split('\n').Select(line =>
                line.StartsWith("//", StringComparison.Ordinal) ? line : line.Length == 0 ? "//" : "// " + line));

        // Stage both texts before publishing either. Save or Build commits the pair through GuestWorkspace.
        var staged = archive.Snapshot();
        staged.SetText(files.Header, header + "\n");
        staged.SetText(files.Source, source + "\n");
        archive.Entries.Add(files.Header, staged.Entries[files.Header]);
        try { archive.Entries.Add(files.Source, staged.Entries[files.Source]); }
        catch { archive.Entries.Remove(files.Header); throw; }
    }
}
