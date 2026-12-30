using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record RigMotion(int Ordinal, string Name, string Label, string Category, int Order, bool Project);
    private RigMotion[] rigMotions = [];
    private GltfRig.Rig? rigLibraryModel;
    private string? rigLibraryLocale;
    private bool syncingLibrary;

    private void RefreshRigLibrary()
    {
        if (RigLibrary is null || syncingLibrary) return;
        bool active = InAnimationWorkspace && rigAnimationSource != null;
        RigViews.Visibility = InAnimationWorkspace && rigPreview != null ? Visibility.Visible : Visibility.Collapsed;
        RigLibrary.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
        RigClipChoices.Visibility = active ? Visibility.Collapsed : Visibility.Visible;
        RigFront.Text = T("Voor", "Front");
        RigSide.Text = T("Zij", "Side");
        RigBack.Text = T("Achter", "Back");
        if (!active) return;

        var title = T("Animatiebibliotheek", "Animation library");
        if (rigLibraryModel != rigPreview || rigLibraryLocale != title)
        {
            rigLibraryModel = rigPreview;
            rigLibraryLocale = RigLibraryTitle.Text = title;
            RigSearchPrompt.Text = T("Zoek clip of ID…", "Search clips or ID…");
            AutomationProperties.SetName(RigSearch, RigSearchPrompt.Text);
            AutomationProperties.SetName(RigLibraryList, title);
            AutomationProperties.SetName(RigLibrarySource, T("Clipbron", "Clip source"));
            RigClearSearch.ToolTip = T("Zoekopdracht wissen", "Clear search");
            AutomationProperties.SetName(RigClearSearch, (string)RigClearSearch.ToolTip);
            RigSourceAll.Content = T("Alle clips", "All clips");
            RigSourceGame.Content = T("Gameclips", "Game clips");
            RigSourceProject.Content = T("Projectclips", "Project clips");
            rigMotions = BuildRigClipChoices(rigAnimationSource!, library: true).Cast<RigClipChoice>()
                .Select(Motion).OrderBy(m => m.Order).ThenBy(m => m.Ordinal).ToArray();
            FilterRigLibrary(this, new RoutedEventArgs());
        }
        SyncMotionSelection();
        UpdateRigMotionLabel();
    }

    private RigMotion Motion(RigClipChoice item)
    {
        var index = item.Ordinal;
        if (index < 0) return new(index, item.Label, item.Label, item.Category, -4, false);
        var rig = rigPreview!;
        var name = rig.Clips[index];
        var category = rig.ClipCategories?[index];
        if (category == "custom")
            return new(index, name, name, T("Eigen clips", "Custom clips"), -3, true);
        var label = item.Label.StartsWith("ASEG ", StringComparison.Ordinal) && item.CategoryOrder < 5
            ? $"{item.Category} · {item.Label}" : item.Label;
        if (rig.EditedClips.Contains(index))
            return new(index, name, label, T("Bewerkt", "Edited clips"), -2, true);
        if (rigAnimationSource!.FromProject && category == null)
            return new(index, name, label, T("Project", "Project"), -1, true);
        return new(index, name, label, item.Category, item.CategoryOrder, false);
    }

    private void FilterRigLibrary(object sender, RoutedEventArgs e)
    {
        if (!ready || syncingLibrary || RigLibraryList == null || RigLibrary.Visibility != Visibility.Visible) return;
        string search = RigSearch.Text.Trim();
        RigClearSearch.Visibility = RigSearch.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        RigSearchPrompt.Visibility = RigSearch.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        bool Match(string field) => field.Contains(search, StringComparison.OrdinalIgnoreCase);
        var entries = rigMotions.Where(m =>
                (RigLibrarySource.SelectedIndex == 0 || m.Ordinal >= 0 && m.Project == (RigLibrarySource.SelectedIndex == 2)) &&
                (Match(m.Name) || Match(m.Label) || Match(m.Category))).ToList();
        var view = new ListCollectionView(entries);
        view.GroupDescriptions.Add(new PropertyGroupDescription(nameof(RigMotion.Category)));
        syncingLibrary = true;
        try { RigLibraryList.ItemsSource = view; }
        finally { syncingLibrary = false; }
        int count = entries.Count(m => m.Ordinal >= 0);
        RigLibraryCount.Text = entries.Count == 0 ? T("Geen clips gevonden.", "No matching clips.")
            : $"{count} / {rigMotions.Length - 1} clips";
        SyncMotionSelection();
    }

    private void SyncMotionSelection()
    {
        if (RigLibraryList.SelectedItem is RigMotion currentMotion && currentMotion.Ordinal == SelectedRigClipOrdinal) return;
        syncingLibrary = true;
        try
        {
            RigLibraryList.SelectedValue = SelectedRigClipOrdinal;
            if (RigLibraryList.SelectedItem is RigMotion selected) RigLibraryList.ScrollIntoView(selected);
        }
        finally { syncingLibrary = false; }
    }

    private void ClearRigSearch(object sender, RoutedEventArgs e)
    {
        RigSearch.Clear();
        RigSearch.Focus();
    }

    private void ChooseRigMotion(object sender, SelectionChangedEventArgs e)
    {
        if (syncingLibrary || RigLibraryList.SelectedItem is not RigMotion selected || SelectedRigClipOrdinal == selected.Ordinal) return;
        SelectRigClipOrdinal(selected.Ordinal);
        if (rigAnimationClip is { } clip && (RigJoints.SelectedItem is not GltfRig.Joint joint ||
            !clip.Channels.Any(c => c.Node == joint.Node))) SelectFirstAnimatedJoint();
    }

    private void UpdateRigMotionLabel()
    {
        var index = SelectedRigClipOrdinal;
        var motion = InAnimationWorkspace && rigLibraryModel == rigPreview ? rigMotions.FirstOrDefault(m => m.Ordinal == index) : null;
        RigTimelineTitle.Text = motion?.Label ?? T("Animatietijdlijn", "Animation timeline");
        RigTimelineTitle.ToolTip = motion is null ? null : $"{motion.Category} · {motion.Name}";
        RigPoseName.Text = motion?.Label ?? T("Ruststand", "Bind pose");
        RigPoseName.ToolTip = RigTimelineTitle.ToolTip;
        RigPoseJoint.Text = (RigJoints.SelectedItem as GltfRig.Joint)?.Label ?? "";
        RigPoseJoint.ToolTip = RigPoseJoint.Text;
        RigPoseJoint.Visibility = RigPoseJoint.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        UpdateRigFrameLabel();
    }

    private void UpdateRigFrameLabel()
    {
        // This is the editor grid, independent of the source clip's sampling frequency.
        RigFrame.Text = rigAnimationClip == null ? "" : $"F {Math.Round(RigScrub.Value * 30)} · 30 fps";
        RigFrame.ToolTip = T("Afspeelkop op het 30 fps-raster van de editor.", "Playhead on the editor’s 30 fps grid.");
    }

    private void SetRigView(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string view } || SceneVisual.Content?.Bounds is not { IsEmpty: false } bounds) return;
        var center = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
        // Extracted XF rigs face +X. Use the glTF +Z convention for other imports.
        bool xf = rigPreview?.Joints.Any(j => j.Label.Contains("_XF_", StringComparison.Ordinal)) == true;
        var front = xf ? new Vector3D(1, 0, 0) : new Vector3D(0, 0, 1);
        var direction = view switch { "front" => front, "back" => -front, _ => new Vector3D(front.Z, 0, front.X) };
        double radius = Math.Max(.15, new Vector3D(bounds.SizeX, bounds.SizeY, bounds.SizeZ).Length / 2);
        var offset = direction * (radius * 3);
        // Frame only the visible axes. A long tail pointing towards the camera should not shrink the pose.
        double aspect = Math.Max(1, Viewport.ActualWidth) / Math.Max(1, Viewport.ActualHeight);
        double width = direction.X == 0 ? bounds.SizeX : bounds.SizeZ;
        double span = Math.Max(.01, Math.Max(width, bounds.SizeY * aspect));
        Viewport.Camera = new OrthographicCamera(center + offset, -offset, new Vector3D(0, 1, 0), span * 1.16)
        {
            NearPlaneDistance = Math.Max(.005, radius / 100), FarPlaneDistance = Math.Max(150, radius * 60)
        };
        RefreshJointMap();
    }
}
