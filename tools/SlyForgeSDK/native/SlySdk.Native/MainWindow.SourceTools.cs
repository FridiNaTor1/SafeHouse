using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.Document;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool wrapSource;
    private bool sourceShortcutsAttached;
    private readonly Dictionary<string, Window> sourceWindows = new(StringComparer.Ordinal);

    private void UpdateSourceTools()
    {
        if (!sourceShortcutsAttached)
        {
            sourceShortcutsAttached = true;
            CodeWorkspace.PreviewKeyDown += (_, e) =>
            {
                if (current != "scripts") return;
                if (Keyboard.Modifiers == ModifierKeys.Control && e.Key is Key.P or Key.G)
                    ShowSourceChooser(e.Key == Key.G);
                else if (Keyboard.Modifiers == (ModifierKeys.Control | ModifierKeys.Shift) &&
                    e.Key == Key.Enter && FloatCodeButton.IsVisible) FloatCode(this, e);
                else return;
                e.Handled = true;
            };
        }
        LocalFindBar.Attach(CodeEditor, settings.Language == "en");
        var visible = current == "scripts" && sourcePath != null;
        if (!visible) LocalFindBar.Visibility = Visibility.Collapsed;
        void Set(Button button, string name, string shortcut, bool show)
        {
            button.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
            AutomationProperties.SetName(button,name);
            button.ToolTip = shortcut.Length == 0 ? name : $"{name} · {shortcut}";
            AutomationProperties.SetAcceleratorKey(button,shortcut);
        }
        Set(QuickFileButton,T("Ga naar bestand of regel", "Go to file or line"),"Ctrl+P",visible);
        Set(LocalFindButton,T("Zoeken en vervangen in bestand", "Find and replace in file"),"Ctrl+H",visible);
        Set(WrapCodeButton,T("Regelterugloop", "Word wrap"),"",visible);
        Set(FloatCodeButton,T("Bewerk in een extra venster","Edit in another window"),"Ctrl+Shift+Enter",
            visible && CanFloatCode(sourcePath));
        SetToolbarActive(WrapCodeButton,wrapSource);
    }

    private void OpenFindBar(object sender, RoutedEventArgs args)
    {
        if (ShaderEditing) RevealShaderCode();
        LocalFindBar.Open();
    }

    private void ToggleCodeWrap(object sender, RoutedEventArgs args)
    {
        if (ShaderEditing) RevealShaderCode();
        CodeEditor.WordWrap = wrapSource = !wrapSource;
        SetToolbarActive(WrapCodeButton,wrapSource);
        CodeEditor.Focus();
    }

    private bool CanFloatCode(string? path) => path != null && !IsCheckoutSource(path) && !IsRuntimeReference(path)
        && !SafeHouseSpliceScripts.IsSource(path) && project?.Entries.ContainsKey(path) == true && CanOpenSource(path);

    private void ScriptTabMenuOpening(object sender, ContextMenuEventArgs e)
    {
        if (sender is not Button { Tag:string path, ContextMenu:{ } menu }) return;
        menu.Items.Clear();
        void Add(string text,string glyph,Action action)
        {
            var item = new MenuItem { Header=text, Icon = SourceGlyph(glyph) };
            item.Click += (_,_)=>Try(action);
            menu.Items.Add(item);
        }
        if (CanFloatCode(path))
            Add(T("Bewerk in extra venster","Edit in another window"),"CopyIcon",()=>OpenSourceWindow(path));
        Add(T("Kopieer relatief pad","Copy relative path"),"DocumentIcon",()=>Clipboard.SetText(path));
        Add(T("Ga naar bestand…","Go to file…"),"ObjectsIcon",()=>ShowSourceChooser(false));
    }

    private System.Windows.Shapes.Path SourceGlyph(string key) => new()
    {
        Style=(Style)FindResource("Glyph"), Data=(Geometry)CodeWorkspace.FindResource(key), Height=14, Width=14
    };

    private void QuickFile(object sender,RoutedEventArgs args) => ShowSourceChooser(false);

    private void ShowSourceChooser(bool line)
    {
        var title = T("Ga naar bestand of regel", "Go to file or line");
        var files = VisibleScriptFiles().Concat(IsGuestProject ? SdkHeaders.All : []).Where(CanOpenSource).Distinct().ToList();
        if (sourcePath != null) { files.Remove(sourcePath); files.Insert(0,sourcePath); }
        var body = new DockPanel { Margin=new Thickness(12) };
        var dialog = new Window
        {
            Owner=this, Title=title, Icon=Icon, Width=Math.Min(570,SystemParameters.WorkArea.Width),
            Height=Math.Min(345,SystemParameters.WorkArea.Height), MinWidth=300, MinHeight=185, Content=body,
            Background=(Brush)FindResource("Panel"), FontFamily=FontFamily, FontSize=FontSize,
            ShowInTaskbar=false, WindowStartupLocation=WindowStartupLocation.CenterOwner
        };
        var hint = new TextBlock { Text=T("Bestandsnaam, bestand:regel of :regel · Enter opent de selectie",
            "File name, file:line or :line · Enter opens the selection"), TextWrapping=TextWrapping.Wrap,
            Foreground=(Brush)FindResource("Muted"), Margin=new Thickness(2,0,2,7) };
        var input = new TextBox { Margin = new Thickness(0,0,0,6), Text = line ? ":" : "" };
        AutomationProperties.SetName(input,title);
        var rows = new ListBox();
        DockPanel.SetDock(hint,Dock.Top);
        DockPanel.SetDock(input,Dock.Top);
        body.Children.Add(hint); body.Children.Add(input); body.Children.Add(rows);
        int targetLine=0;
        void Refresh()
        {
            var query = input.Text.Trim().Replace('\\','/');
            int split = query.LastIndexOf(':');
            targetLine=0;
            if (split>=0 && int.TryParse(query.AsSpan(split+1),out var n) && n>0)
            {
                targetLine = n;
                query = query[..split];
            }
            rows.ItemsSource = files.Where(f => f.Contains(query,StringComparison.OrdinalIgnoreCase))
                .OrderBy(f => query.Length == 0 || Path.GetFileName(f).StartsWith(query,StringComparison.OrdinalIgnoreCase) ? 0 : 1)
                .ToArray();
            if (rows.Items.Count>0) rows.SelectedIndex=0;
        }
        input.TextChanged += (_,_) => Refresh();
        dialog.Loaded += (_,_) => { input.Focus(); input.CaretIndex=input.Text.Length; };
        dialog.PreviewKeyDown += (_,e) =>
        {
            if (e.Key==Key.Escape) dialog.DialogResult=false;
            else if (e.Key==Key.Enter && rows.SelectedItem!=null) dialog.DialogResult=true;
            else if (e.Key is Key.Up or Key.Down && rows.Items.Count>0)
            {
                rows.SelectedIndex=Math.Clamp(rows.SelectedIndex+(e.Key==Key.Up ? -1 : 1),0,rows.Items.Count-1);
                rows.ScrollIntoView(rows.SelectedItem);
            }
            else return;
            e.Handled=true;
        };
        rows.MouseDoubleClick += (_,e) =>
        {
            if (e.OriginalSource is DependencyObject target && ItemsControl.ContainerFromElement(rows,target) is ListBoxItem)
                dialog.DialogResult=true;
        };
        Refresh();
        if (dialog.ShowDialog()==true && rows.SelectedItem is string file)
            Try(()=> { OpenText(file); if(targetLine>0) EditorJump(targetLine); else CodeEditor.Focus(); });
    }

    private void InvalidateSourceDocument(string path)
    {
        if (sourceWindows.TryGetValue(path, out var detached)) detached.Close();
        scriptDocuments.Remove(path);
    }

    private void ApplySourceEdit(string path,TextDocument document)
    {
        if (project is null || !scriptDocuments.TryGetValue(path,out var state) || state.Source!=document) return;
        var text=document.Text;
        if (SdkHeaders.Is(path)) return;
        if ((IsNativeSource(path) || GuestShaders.Source(path) || path == GuestWorkspace.Manifest)
            && project.Entries.TryGetValue(path, out var bytes)
            && bytes.AsSpan().StartsWith(System.Text.Encoding.UTF8.Preamble) && !text.StartsWith('\uFEFF'))
            text = "\uFEFF" + text;
        project.SetText(path,text);
        if (IsGuestProject)
        {
            ResetOverviewActivity();
            if (path == GuestWorkspace.Manifest) GuestWorkspace.SyncVersion(project,text);
        }
        modified = true;
        if (GuestShaders.Source(path) || path == GuestWorkspace.Manifest && GuestShaders.Present(project))
            ShaderSourceChanged(path);
        if (IsLuaDebugDocument) UpdateLuaDebuggerControls();
        QueueScriptAnalysis();
    }
}
