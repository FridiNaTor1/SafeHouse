using System.Globalization;
using System.IO;
using System.Windows;
using Microsoft.Win32;

namespace SlySdk.Native;

// Each field edits a specific SDK source declaration. A change to a starter
// must fail visibly here instead of silently publishing an unmodified copy.
internal sealed record ModExampleSetting(string Caption, string File, string Prefix, string Initial, string Suffix,
    int Maximum, int TextLimit = 48)
{
    internal string? Error(string value, Func<string, string, string> t)
    {
        if (Maximum > 0)
            return int.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out int n) && n >= 1 && n <= Maximum
                ? null : t($"Kies een geheel getal van 1 tot {Maximum}.", $"Choose a whole number from 1 to {Maximum}.");
        return value.Length > 0 && value.Length <= TextLimit && value.All(c => c is >= ' ' and <= '~' && c != '&')
            ? null : t($"Gebruik 1 tot {TextLimit} zichtbare ASCII-tekens zonder &.", $"Use 1–{TextLimit} printable ASCII characters without &.");
    }

    internal void Apply(ProjectArchive archive, string value)
    {
        var line = Prefix + Initial + Suffix;
        var source = archive.ReadText(File);
        var index = source.IndexOf(line, StringComparison.Ordinal);
        if (index < 0 || index != source.LastIndexOf(line, StringComparison.Ordinal))
            throw new InvalidDataException($"SDK source mismatch in {File}.");
        var replacement = Maximum == 0 ? value.Replace("\\", "\\\\").Replace("\"", "\\\"")
            : int.Parse(value, CultureInfo.InvariantCulture).ToString(CultureInfo.InvariantCulture);
        archive.SetText(File, source.Replace(line, Prefix + replacement + Suffix, StringComparison.Ordinal));
    }
}

internal partial class ModExampleProjectWindow : Window
{
    internal string? CreatedFile { get; private set; }

    internal ModExampleProjectWindow(ExampleCard choice, ModExampleSetting setting, Func<string, string, string> t,
        Func<string, string, string, string, ProjectArchive> make, Func<bool> allowSwitch)
    {
        InitializeComponent();
        Title = t("Eigen C++-project", "Your C++ project");
        Starter.Text = choice.Title;
        Summary.Text = t("PAL + USA   /   Nieuwe map met eigen broncode en instellingen",
            "PAL + USA   /   New folder with your own source and settings");
        NameCaption.Text = t("Projectnaam en mapnaam", "Project and folder name");
        IdCaption.Text = t("Mod-ID", "Mod ID");
        NewId.Content = t("Nieuwe ID", "New ID");
        IdHelp.Text = t("Gebruik kleine letters, cijfers, punt, streepje of _. Gebruik dezelfde ID alleen bij updates van je eigen mod.",
            "Use lowercase letters, digits, dot, dash or _. Reuse an ID only when updating your own mod.");
        AuthorCaption.Text = t("Auteur", "Author");
        SettingCaption.Text = setting.Caption;
        if (setting.Maximum == 0) InitialValue.MaxLength = setting.TextLimit;
        SettingHelp.Text = setting.File + "   /   " + (setting.Maximum == 0
            ? t($"1–{setting.TextLimit} ASCII-tekens zonder &", $"1–{setting.TextLimit} ASCII characters without &")
            : t($"Geheel getal van 1 tot {setting.Maximum}", $"Whole number from 1 to {setting.Maximum}"));
        FolderCaption.Text = t("Maak een nieuwe projectmap in", "Create a new project folder in");
        Browse.Content = t("Kiezen…", "Browse…");
        Contents.Text = t("Bewaar de hele map met .slyn, manifest.json en src. Bouw later het .sly3mod-pakket om te delen.",
            "Keep the whole folder with .slyn, manifest.json and src. Build a .sly3mod later for sharing.");
        Cancel.Content = t("Annuleren", "Cancel");
        Create.Content = t("Maken en openen", "Create and open");
        ProjectName.Text = t("Mijn mod", "My mod");
        Author.Text = t("Maker", "Creator");
        InitialValue.Text = setting.Initial;
        ParentFolder.Text = PortableProjects.Folder ?? Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
        var suffix = NewSuffix();
        bool automatic = true, updating = false;
        ProjectName.TextChanged += (_, _) => Refresh();
        PackageId.TextChanged += (_, _) =>
        {
            if (updating) return;
            automatic = false;
            Refresh();
        };
        NewId.Click += (_, _) => { suffix = NewSuffix(); automatic = true; Refresh(); };
        Author.TextChanged += (_, _) => Refresh();
        InitialValue.TextChanged += (_, _) => Refresh();
        ParentFolder.TextChanged += (_, _) => Refresh();
        Browse.Click += (_, _) =>
        {
            var picker = new OpenFolderDialog { Title = FolderCaption.Text };
            PortableProjects.Configure(picker);
            if (Directory.Exists(ParentFolder.Text)) picker.InitialDirectory = ParentFolder.Text;
            if (picker.ShowDialog(this) == true) ParentFolder.Text = picker.FolderName;
        };
        Loaded += (_, _) => { ProjectName.Focus(); ProjectName.SelectAll(); };
        Create.Click += (_, _) =>
        {
            var target = Refresh();
            if (target == null) return;
            try
            {
                var archive = make(ProjectName.Text.Trim(), Author.Text.Trim(), PackageId.Text, InitialValue.Text.Trim());
                if (!allowSwitch()) return;
                CreatedFile = GuestWorkspace.CreateRecovered(archive, target);
                DialogResult = true;
            }
            catch (Exception issue) when (issue is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException)
            {
                Problem.Text = issue.Message;
            }
        };
        Refresh();

        static string NewSuffix() => Guid.NewGuid().ToString("N")[..8];

        string? Refresh()
        {
            var name = ProjectName.Text.Trim();
            var folder = ParentFolder.Text.Trim();
            var author = Author.Text.Trim();
            Destination.Text = "";
            Create.IsEnabled = false;
            Problem.Text = "";
            try
            {
                if (name.Length is < 1 or > 48 || ProjectArchive.ValidatePath(name).Length != 1)
                    throw new InvalidDataException();
                if (automatic)
                {
                    var id = ProjectArchive.Create(name, "", "").Manifest["id"]!.ToString();
                    updating = true;
                    PackageId.Text = id[..Math.Min(48, id.Length)] + "-" + suffix;
                    updating = false;
                }
            }
            catch (Exception e) when (e is ArgumentException or InvalidDataException)
            {
                Problem.Text = t("Kies een geldige mapnaam van 1 tot 48 tekens.", "Choose a valid folder name of 1–48 characters.");
                return null;
            }

            var target = Path.Combine(folder, name);
            var project = Path.Combine(target, name + ".slyn");
            Destination.Text = project;
            if (!GuestLibrary.ValidId(PackageId.Text))
                Problem.Text = t("Ongeldige mod-ID. Begin met een kleine letter of cijfer of kies Nieuwe ID.",
                    "Invalid mod ID. Start with a lowercase letter or digit, or choose New ID.");
            else if (author.Length is < 1 or > 120 || author.Any(char.IsControl))
                Problem.Text = t("Vul je auteursnaam in.", "Enter an author name.");
            else if (setting.Error(InitialValue.Text.Trim(), t) is { } problem) Problem.Text = problem;
            else if (!Path.IsPathFullyQualified(folder) || folder.StartsWith(@"\\", StringComparison.Ordinal) || !Directory.Exists(folder))
                Problem.Text = t("Kies een bestaande lokale map.", "Choose an existing local folder.");
            else if (Path.Exists(target))
                Problem.Text = t("Deze mapnaam is al in gebruik. Kies een andere naam of locatie.",
                    "This name is already in use. Choose a different name or location.");
            else
            {
                Create.IsEnabled = true;
                return project;
            }
            return null;
        }
    }
}
