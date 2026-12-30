using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class GuestInspectionWindow : Window
{
    private readonly Func<string,string,string> T;
    private readonly CancellationTokenSource lifetime = new();
    private string report = "";
    internal Task Check { get; private set; } = Task.CompletedTask;

    internal GuestInspectionWindow(Window owner, Func<string,string,string> translate, GuestBuild.Result? build=null)
    {
        InitializeComponent();
        Owner = owner;
        T = translate;
        Title = build == null ? T("C++-gereedschap", "C++ tools") : T("WASM-inspectie", "WASM inspection");
        Copy.Content = T("Kopieer rapport", "Copy report");
        Retry.Content = T("Opnieuw", "Check again");
        Done.Content = T("Sluiten", "Close");
        Closed += (_,_) => { lifetime.Cancel(); lifetime.Dispose(); };
        if (build == null) Loaded += RunCheck;
        else
        {
            Retry.Visibility = Visibility.Collapsed;
            Heading.Text = Path.GetFileName(build.Package);
            Detail.Text = T("Dit is de inhoud van de nieuwe build. Het pakket is niet geïnstalleerd.",
                "These are the contents of the new build. The package has not been installed.");
            // Use the manifest already validated by the compiler. A file in
            // dist may have changed since that build completed.
            var compatibility = build.BuiltInfo == null ? null : GuestCompatibility.Describe(build.BuiltInfo);
            if (compatibility != null)
            {
                var dutch = T("nl","en") == "nl";
                CompatibilityTitle.Text = T("Editie en vereisten", "Edition and requirements");
                Compatibility.Text = GuestCompatibility.Summary(compatibility,dutch);
                CompatibilityAdvice.Text = GuestCompatibility.HostAdvice(dutch);
                CompatibilityPanel.Visibility = Visibility.Visible;
            }
            ShowModule(build.Abi,build.Inspection,build.Sha256,
                new { package=Heading.Text,build.Abi,build.Sha256,build.Inspection,compatibility });
        }
    }

    private void RunCheck(object sender,RoutedEventArgs args) => Check = CheckAsync(lifetime.Token);

    private async Task CheckAsync(CancellationToken token)
    {
        Retry.IsEnabled = Copy.IsEnabled = false;
        Results.Visibility = Visibility.Collapsed;
        Busy.Visibility = Visibility.Visible;
        Heading.Foreground = (Brush)FindResource("Text");
        Heading.Text = T("C++-gereedschap controleren…", "Checking C++ tools…");
        Detail.Text = T("We bouwen een tijdelijk testpakket met C en C++. Je project en de game blijven ongewijzigd.",
            "Building a temporary test package with C and C++. Your project and game stay unchanged.");
        try
        {
            var result = await Task.Run(()=>GuestDoctor.Check(token),token);
            if (token.IsCancellationRequested) return;
            Heading.Text = T("Gereed om mods te bouwen", "Ready to build mods");
            Heading.Foreground = (Brush)FindResource("Good");
            var compiler = result.Compiler.Split(" (")[0];
            var linker = result.Linker.Split(" (")[0];
            Detail.Text = $"{compiler}  ·  {linker}  ·  " +
                T($"{result.Inputs.Count} bestanden gecontroleerd\nC en C++ gecompileerd. Het tijdelijke testpakket is gecontroleerd en verwijderd.",
                  $"{result.Inputs.Count} files verified\nCompiled C and C++. Verified and removed the temporary test package.");
            ShowModule(result.Abi,result.Module,result.PackageSha256,result);
        }
        catch (Exception error) when (!token.IsCancellationRequested)
        {
            Heading.Foreground = (Brush)FindResource("Failure");
            Heading.Text = T("Controle mislukt", "Check failed");
            Detail.Text = report = error.Message;
            Copy.IsEnabled = true;
        }
        catch (Exception) when (token.IsCancellationRequested) { }
        finally { Retry.IsEnabled = true; Busy.Visibility = Visibility.Collapsed; }
    }

    private void ShowModule(string abi, GuestModuleReport module, string sha, object data)
    {
        Busy.Visibility = Visibility.Collapsed;
        Results.Visibility = Visibility.Visible;
        Target.Text = "WebAssembly  ·  wasm32  ·  ABI " + abi;
        Limits.Text = T($"Geheugen {module.InitialMemoryBytes/1024} KiB bij start, maximaal {module.MaximumMemoryBytes/1048576.0:g} MiB",
                        $"Memory {module.InitialMemoryBytes/1024} KiB initial, {module.MaximumMemoryBytes/1048576.0:g} MiB maximum")
            + $"\n{T("Linkerstack","Linker stack")} {module.LinkerStackBytes/1024} KiB";
        Calls.Text = T("Gebruikte API’s", "Imported APIs") + $"  ·  {module.Imports.Length}";
        Publishes.Text = T("Exports van de mod", "Mod exports") + $"  ·  {module.Exports.Length}";
        Imports.Children.Clear();
        Exports.Children.Clear();
        foreach (var item in module.Imports) AddRow(Imports,item.Module+"."+item.Name,item.Signature);
        foreach (var item in module.Exports)
            AddRow(Exports,item.Name,item.Signature ?? T("lineair geheugen","linear memory"));
        HashLabel.Text = T("Pakket","Package") + "  ·  SHA-256";
        Hash.Text = sha;
        report = JsonSerializer.Serialize(data,new JsonSerializerOptions{WriteIndented=true});
        Copy.IsEnabled = true;
    }

    private static void AddRow(Panel host,string symbol,string signature)
    {
        var row = new WrapPanel();
        foreach (string value in new[]{symbol,signature})
            row.Children.Add(new TextBlock { Text=value,TextWrapping=TextWrapping.Wrap,FontFamily=new FontFamily("Consolas"),
                Margin=new Thickness(0,2,10,2), Foreground=(Brush)host.FindResource(value==symbol?"Text":"Muted") });
        host.Children.Add(row);
    }

    private void CopyReport(object sender,RoutedEventArgs args)
    {
        try { Clipboard.SetText(report); }
        catch (System.Runtime.InteropServices.COMException) { Detail.Text=T("Klembord bezet. Probeer opnieuw.","Clipboard busy. Try again."); }
    }

    private void Dismiss(object sender,RoutedEventArgs args) => Close();
}
