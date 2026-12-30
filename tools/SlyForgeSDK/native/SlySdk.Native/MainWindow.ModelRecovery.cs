using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string ModelDraftEntry = "editor/model-builder.json";
    private string ModelDraftFolder => Path.Combine(recoveryFolder!, "ModelBuilder");
    private readonly List<(ProjectRecovery Owner, string Source, byte[] Saved)> appliedModels = [];

    // A project checkpoint already in flight when the model was applied cannot acknowledge the new edit.
    private void ClearAppliedModelDrafts(ProjectArchive? checkpoint = null)
    {
        var acknowledged = new HashSet<string>();
        // A newly checkpointed revision supersedes all previous edits to the same asset.
        foreach (var item in appliedModels.AsEnumerable().Reverse().ToArray())
        {
            if (checkpoint != null && !acknowledged.Contains(item.Source) &&
                (!checkpoint.Entries.TryGetValue(item.Source, out var saved) || !ReferenceEquals(saved, item.Saved))) continue;
            acknowledged.Add(item.Source);
            appliedModels.Remove(item);
            DiscardModelDraft(item.Owner);
        }
    }

    private void DiscardModelDraft(ProjectRecovery owner)
    {
        try { owner.Discard(); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Warning); }
    }

    private sealed class ModelDraft : IDisposable
    {
        private readonly MainWindow host;
        private readonly ModelBuilderWindow editor;
        private readonly string title;
        private readonly DispatcherTimer timer = new(DispatcherPriority.Background);
        private ProjectRecovery? lease;
        private bool writing, touched, closed;
        private long pending;

        internal ModelDraft(MainWindow host, ModelBuilderWindow editor, ProjectRecovery? recovered)
        {
            this.host = host;
            this.editor = editor;
            lease = recovered;
            title = editor.Title;
            if (recovered != null)
            {
                title += host.T(" · Herstelde kopie", " · Recovered copy");
                editor.Title = title;
                editor.PlaceInScene.IsChecked = false;
            }
            timer.Tick += async (_, _) => await Write();
            editor.DraftChanged += Queue;
        }

        private void Queue()
        {
            touched = true;
            if (pending == 0) pending = Environment.TickCount64;
            if (writing || closed) return;
            timer.Stop();
            timer.Interval = TimeSpan.FromMilliseconds(Math.Clamp(10000 - (Environment.TickCount64 - pending), 1, 1500));
            timer.Start();
        }

        private async Task Write()
        {
            timer.Stop();
            if (closed || writing) return;
            writing = true;
            pending = 0;
            try
            {
                if (editor.CaptureRecoveryModel() is not { } model) { Queue(); return; }
                var owner = lease ??= ProjectRecovery.Start(host.ModelDraftFolder);
                var origin = host.project?.Name ?? "";
                // CollectDocument snapshots the arrays on the dispatcher. Mesh edits replace immutable parts.
                await Task.Run(() =>
                {
                    var bytes = model.Encode();
                    ModelBuilderDocument.Read(bytes);
                    var archive = ProjectArchive.Create(model.Name, "SlyForge", origin);
                    archive.Entries[ModelDraftEntry] = bytes;
                    ProjectSession.Read(archive).Write(archive, "assets", ModelDraftEntry);
                    owner.Write(archive, null, null);
                });
                if (!closed) editor.Title = title + host.T(" · Herstelkopie ", " · Recovery copy ") + DateTime.Now.ToString("HH:mm:ss");
            }
            catch (Exception issue)
            {
                if (closed) return;
                editor.Title = title + host.T(" · Concept niet bijgewerkt", " · Draft not updated");
                host.LogBuild(editor.Title + " · " + issue.Message, OutputLevel.Warning);
                if (issue is IOException or UnauthorizedAccessException)
                {
                    timer.Interval = TimeSpan.FromSeconds(30);
                    timer.Start();
                }
            }
            finally
            {
                writing = false;
                if (pending != 0 && !closed) Queue();
            }
        }

        internal void Applied(string source)
        {
            if (lease == null) return;
            host.appliedModels.Add((lease, source, host.project!.Entries[source]));
            lease = null;
        }

        internal void ClosedWithoutSaving()
        {
            // Closing a just-reopened draft without edits means Later. Otherwise Closing asked for explicit discard.
            if (touched && lease != null) host.DiscardModelDraft(lease);
        }

        public void Dispose()
        {
            closed = true;
            editor.DraftChanged -= Queue;
            timer.Stop();
            lease?.Dispose();
        }
    }

    private bool OfferModelRecovery()
    {
        if (recoveryFolder == null || recoveryOpen) return false;
        recoveryOpen = true;
        try
        {
            foreach (var owner in ProjectRecovery.Pending(ModelDraftFolder))
            {
                bool transferred = false;
                try
                {
                    var snapshot = owner.Read();
                    var archive = snapshot.Archive;
                    if (archive.Entries.Count != 2 || !archive.Entries.TryGetValue(ModelDraftEntry, out var bytes) ||
                        ProjectSession.Read(archive).ActiveDocument != ModelDraftEntry)
                        throw new InvalidDataException(T("Ongeldig modelconcept.", "Invalid model draft."));
                    var model = ModelBuilderDocument.Read(bytes);
                    switch (AskModelRecovery(model, archive.Description, snapshot.Info.SavedUtc))
                    {
                        case RecoveryAction.Restore:
                            // Never treat a recovered model as permission to replace a project asset.
                            OpenModelBuilder(model, recoveredModel: owner);
                            transferred = true;
                            break;
                        case RecoveryAction.Discard:
                            DiscardModelDraft(owner);
                            break;
                    }
                    return true;
                }
                catch (Exception issue)
                {
                    LogBuild(T("Modelconcept behouden · ", "Model draft kept · ") + issue.Message, OutputLevel.Warning);
                }
                finally { if (!transferred) owner.Dispose(); }
            }
            return false;
        }
        finally { recoveryOpen = false; }
    }

    private RecoveryAction AskModelRecovery(ModelBuilderDocument model, string origin, DateTime saved)
    {
        var choice = RecoveryAction.Later;
        var popup = new Window
        {
            Owner = this, ShowInTaskbar = false, Icon = Icon, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Clamp(ActualWidth - 24, 380, 520), MinWidth = 380, MaxHeight = Math.Clamp(ActualHeight-24, 250, 600),
            SizeToContent = SizeToContent.Height, Background = (Brush)FindResource("WindowBackground"),
            Foreground = (Brush)FindResource("Text"), Title = T("Model herstellen", "Recover model"),
            FontSize = Math.Clamp(FontSize, 13, 16), FontFamily = FontFamily
        };
        NameScope.SetNameScope(popup, new NameScope());
        var root = new DockPanel { Margin = new Thickness(16) };
        popup.Content = root;
        var actions = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right };
        DockPanel.SetDock(actions, Dock.Bottom);
        root.Children.Add(actions);
        var info = new StackPanel();
        root.Children.Add(new ScrollViewer { Content = info, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        var label = new TextBlock { Text = model.Name, FontSize = popup.FontSize + 5, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap };
        info.Children.Add(label);
        var stamp = saved.ToLocalTime().ToString("yyyy-MM-dd HH:mm:ss");
        info.Children.Add(new TextBlock { Foreground = (Brush)FindResource("Muted"), TextWrapping = TextWrapping.Wrap,
            Text = stamp + T($" · {model.Parts.Length} onderdelen", $" · {model.Parts.Length} parts") +
                (origin == "" ? "" : Environment.NewLine + origin) });
        string destination = project == null || IsGuestProject ? T("een nieuw project", "a new project") : $"“{project.Name}”";
        var message = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0,12,0,6),
            Text = T($"Bekijk dit concept in de modelbouwer. Pas na ‘Bewaar in project’ wordt het als nieuw model aan {destination} toegevoegd. Het origineel blijft behouden.",
                $"Review this draft in Model Builder. Only ‘Save to project’ adds it as a new model to {destination}. The original stays unchanged.") };
        info.Children.Add(message);
        Button Add(string name, string text, RecoveryAction action)
        {
            var button = new Button { Content = text, Margin = new Thickness(6,6,0,0), MinHeight = 30 };
            popup.RegisterName(name, button);
            if (action == RecoveryAction.Restore) button.Style = (Style)FindResource("Primary");
            button.Click += (_, _) =>
            {
                if (action == RecoveryAction.Discard && MessageBox.Show(popup,
                    T("Dit modelconcept definitief verwijderen?", "Permanently discard this model draft?"),
                    popup.Title, MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) != MessageBoxResult.Yes) return;
                choice = action;
                popup.Close();
            };
            actions.Children.Add(button);
            return button;
        }
        Add("ModelDiscard", T("Verwijderen…", "Discard…"), RecoveryAction.Discard);
        var later = Add("ModelLater", "Later", RecoveryAction.Later);
        later.IsCancel = true;
        Add("ModelRestore", T("Open als kopie", "Open as copy"), RecoveryAction.Restore);
        popup.Loaded += (_, _) => later.Focus();
        popup.ShowDialog();
        return choice;
    }
}
