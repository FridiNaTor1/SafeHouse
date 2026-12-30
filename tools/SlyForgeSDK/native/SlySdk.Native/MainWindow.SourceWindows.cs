using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void FloatCode(object sender, RoutedEventArgs args)
    {
        if (sourcePath != null) Try(()=>OpenSourceWindow(sourcePath));
    }

    private void OpenSourceWindow(string path)
    {
        if (!CanFloatCode(path) || project == null) return;
        if (sourceWindows.TryGetValue(path, out var existing))
        {
            if (existing.WindowState==WindowState.Minimized) existing.WindowState=WindowState.Normal;
            existing.Activate();
            return;
        }

        // Every view uses the document owned by the project, including its undo stack.
        var session = projectSession;
        var state=GetScriptDocument(path);
        bool native=IsNativeSource(path);
        bool luaFile=IsLuaSource(path);
        var editor = new TextEditor
        {
            Name="DetachedEditor", Document=state.Source, ShowLineNumbers=true,
            FontFamily=CodeEditor.FontFamily, FontSize=CodeEditor.FontSize,
            Foreground=CodeEditor.Foreground, Background=CodeEditor.Background,
            LineNumbersForeground=CodeEditor.LineNumbersForeground, Padding=new Thickness(5),
            WordWrap=wrapSource, SyntaxHighlighting=native ? cppHighlighting : luaFile ? lua : jsonHighlighting
        };
        AutomationProperties.SetName(editor,path);
        editor.Options.HighlightCurrentLine=true;
        editor.TextArea.TextView.CurrentLineBackground=CodeEditor.TextArea.TextView.CurrentLineBackground;
        editor.TextArea.TextView.CurrentLineBorder=null;
        var layout=new DockPanel { Background=(Brush)FindResource("Panel") };
        var window=new Window
        {
            Owner=this, Title=$"{path}  —  {project.Name}  ·  SlyForge", Icon=Icon, Content=layout,
            Width=Math.Min(850,SystemParameters.WorkArea.Width), Height=Math.Min(630,SystemParameters.WorkArea.Height),
            MinWidth=365, MinHeight=270, WindowStartupLocation=WindowStartupLocation.CenterOwner,
            Background=(Brush)FindResource("Panel"), FontFamily=FontFamily, FontSize=FontSize,
            ShowActivated=ShowActivated, ShowInTaskbar=!IsSmokeTest()
        };
        AutomationProperties.SetAutomationId(window,"DetachedSource");
        bool Current()=>session==projectSession && sourceWindows.GetValueOrDefault(path)==window;
        void Sync(object? sender,EventArgs args)
        {
            // CodeChanged already handles the foreground buffer when it is this document.
            if (Current() && CodeEditor.Document!=state.Source) ApplySourceEdit(path,state.Source);
        }
        void Go(string target,int line)
        {
            if (!Current()) return;
            if (target==path)
            {
                line=Math.Clamp(line,1,editor.Document.LineCount);
                editor.CaretOffset=editor.Document.GetLineByNumber(line).Offset;
                editor.ScrollToLine(line);
                editor.Focus();
                return;
            }
            Try(()=> { Activate(); OpenText(target); if (sourcePath==target) EditorJump(line); });
        }
        var actions=new WrapPanel { Margin=new Thickness(5,3,5,3) };
        DockPanel.SetDock(actions,Dock.Top);
        layout.Children.Add(actions);
        var find=new SourceFindBar();
        find.Attach(editor, settings.Language=="en");
        DockPanel.SetDock(find,Dock.Top);
        layout.Children.Add(find);
        var caret=new TextBlock { Foreground=(Brush)FindResource("Muted"), Margin=new Thickness(8,3,8,3), TextTrimming=TextTrimming.CharacterEllipsis };
        DockPanel.SetDock(caret,Dock.Bottom);
        layout.Children.Add(caret);
        layout.Children.Add(editor);
        void UpdatePosition()
        {
            string lang = native ? IsGuestProject
                ? (GuestWorkspace.UsesC(path, project!.Entries.Keys) ? "C · WASM" : "C++ · WASM")
                : "C++" : luaFile ? "Lua" : "JSON";
            caret.Text=$"{lang}      Ln {editor.TextArea.Caret.Line}, Col {editor.TextArea.Caret.Column}      UTF-8     ·     {path}";
        }
        void SaveProjectFromWindow()
        {
            if (!Current()) return;
            // Do not route Ctrl+S to the engine file or level visible in the main window.
            Try(()=>Save(false));
        }
        void OpenInMain()
        {
            if (!Current()) return;
            int offset=editor.CaretOffset;
            Activate();
            OpenText(path);
            if (CodeEditor.Document==state.Source)
            {
                CodeEditor.CaretOffset=offset;
                CodeEditor.Focus();
                CodeEditor.TextArea.Caret.BringCaretToView();
            }
        }
        void Tool(string label,string icon,string key,Action action,bool text=false)
        {
            var content=new StackPanel { Orientation=Orientation.Horizontal };
            content.Children.Add(SourceGlyph(icon));
            if (text) content.Children.Add(new TextBlock { Text=label,Margin=new Thickness(6,0,0,0) });
            var button=new Button { Style=(Style)FindResource("ToolbarIcon"),Content=content,
                ToolTip=key.Length==0 ? label : $"{label} · {key}" };
            AutomationProperties.SetName(button,label);
            if (key.Length != 0)
            {
                void RefreshKey()
                {
                    var chord = ShortcutText(key);
                    button.ToolTip = $"{label} · {chord}";
                    AutomationProperties.SetAcceleratorKey(button, chord);
                }
                RefreshKey();
                ShortcutLabelsChanged += RefreshKey;
                window.Closed += (_, _) => ShortcutLabelsChanged -= RefreshKey;
            }
            button.Click+=(_,_)=> { if (Current()) Try(action); };
            actions.Children.Add(button);
        }
        Tool(T("Project opslaan","Save project"),"SaveIcon","Ctrl+S",SaveProjectFromWindow,true);
        Tool(T("Ongedaan maken","Undo"),"UndoIcon","Ctrl+Z",()=>editor.Undo());
        Tool(T("Opnieuw","Redo"),"RedoIcon","Ctrl+Y",()=>editor.Redo());
        Tool(T("Zoeken en vervangen","Find and replace"),"SearchIcon","Ctrl+H",find.Open);
        Tool(T("Regelterugloop","Word wrap"),"SourceWrapIcon","",()=>editor.WordWrap=!editor.WordWrap);
        Tool(T("Toon in hoofdvenster","Show in main window"),"OverviewIcon","",OpenInMain,true);
        if (IsGuestProject)
            Tool(T("Bouwen","Build"),"BuildIcon","Ctrl+Shift+B",()=>Run("buildGuest"),true);
        Tool(T("Testen","Playtest"),"PlayIcon","F5",()=>Run("playtest"),true);
        CppEditorAssistance? cpp=null;
        if (native)
            cpp = new CppEditorAssistance(editor,()=>Current()?path:null,
                ()=>project is {} archive ? ProjectScriptPaths().Where(IsNativeSource).Select(file=>(file,archive.ReadText(file))) : [],
                ()=>projectSession,()=>settings.ClangdPath,Go,message=>Log(message),()=>settings.Language=="en",OutputPane.CopyPlainText);
        else
            _=new ScriptCompletion(editor,()=>!luaFile,()=>settings.Language=="en",()=>path==SafeHouseLuaMods.ProjectSource,
                Current,()=>project is {} archive ? ProjectScriptPaths().Where(IsLuaSource).Select(file=>(file,archive.ReadText(file))) : [],
                ()=>path,Go);
        window.PreviewKeyDown+=(_,e)=>
        {
            var action = ShortcutAction(e);
            if (action == "save") { if (!e.IsRepeat) SaveProjectFromWindow(); }
            else if (e.Key==Key.F && Keyboard.Modifiers==ModifierKeys.Control) find.Open();
            else if (action == "buildGuest" && IsGuestProject)
            { if (!e.IsRepeat && GuestCompileButton.IsEnabled) Run("buildGuest"); }
            else if (action == "playtest") { if (!e.IsRepeat) Run("playtest"); }
            else return;
            e.Handled=true;
        };
        editor.TextArea.Caret.PositionChanged+=(_,_)=>UpdatePosition();
        window.Loaded+=(_,_) =>
        {
            editor.CaretOffset=Math.Min(state.Source==CodeEditor.Document ? CodeEditor.CaretOffset : state.CaretOffset,state.Source.TextLength);
            editor.ScrollToLine(editor.TextArea.Caret.Line);
            UpdatePosition();
            editor.Focus();
        };
        window.Closed+=(_,_) =>
        {
            sourceWindows.Remove(path);
            state.Source.TextChanged-=Sync;
            cpp?.Dispose();
            editor.Document=null;
        };
        sourceWindows.Add(path,window);
        state.Source.TextChanged+=Sync;
        try { window.Show(); }
        catch { window.Close(); throw; }
    }
}
