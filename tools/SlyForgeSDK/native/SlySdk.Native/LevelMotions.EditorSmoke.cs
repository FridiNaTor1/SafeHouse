using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Threading;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

// Consumer of the real on-demand reader. Keep all local game/model data in memory.
// Use from SmokeLevelClips after the starter cast member has been selected.
internal sealed partial class LevelMotions
{
    internal async Task SmokeMotionEditor(Actor actor, Game other, Func<GltfModels.Part,Brush> surface,
        bool english, Action<bool,string> check)
    {
        var title = $"{sourceGame.Region} {actor.Group}";
        void Verify(bool success, string step) => check(success, title + " · " + step);
        static void Click(Button button)
        {
            if (!button.IsEnabled) throw new InvalidOperationException(button.Name + " disabled");
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        // All three starter characters have this previously filtered clip.
        var index = Array.FindIndex(records, c => c.Id == 751);
        Verify(index >= 0 && Bound, "scripted motion and skin");
        var ordinal = Embedded + index;
        var match = await CompatibleActorAsync(other, actor, records[index].Offset, CancellationToken.None);
        Verify(match != null && match.Oid == actor.Oid && match.Group == actor.Group &&
            match.World == actor.World && match.ClassId == actor.ClassId, "same clip in " + other.Region);
        // Start on a genuine level clip if there is no embedded motion.
        var initial = Embedded == 0 ? (ordinal == 0 ? 1 : 0) : -1;
        var model = initial >= 0 ? await Decode(initial, CancellationToken.None) : Model;
        var library = new RigWorkshop.LevelSource(Rig.Clips, Embedded, initial, Bound, Decode);
        var studio = new RigWorkshop(model, actor.Group, false, english, surface, levels: library, projectSave: true)
        {
            Width = 864, Height = 590, ShowInTaskbar = false, ShowActivated = false,
            WindowStartupLocation = WindowStartupLocation.Manual, Top = -32000, Left = -32000, Opacity = 0
        };
        try
        {
            studio.Show();
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            var baseline = studio.Data;
            var count = studio.Clips.Items.Count;
            Click(studio.Library);
            Verify(studio.LibraryItems.Items.Count == Rig.Clips.Length, "all clips visible in the search index");
            studio.LibraryScope.SelectedIndex = 2;
            studio.LibrarySearch.Text = "ASEG 751 ·";
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            studio.UpdateLayout();
            Verify(studio.LibraryItems.Items.Count == 1 && studio.LibraryOpen.IsEnabled, "search selects ASEG 751");
            foreach (var control in new FrameworkElement[] {studio.LibraryScope, studio.LibrarySearch,
                studio.LibraryItems, studio.LibraryOpen, studio.LibraryCancel})
            {
                var point = control.TranslatePoint(new Point(),studio);
                Verify(control.IsVisible && control.ActualWidth > 0 && control.ActualHeight > 0 &&
                    point.X >= -1 && point.Y >= -1 && point.X + control.ActualWidth <= studio.ActualWidth + 1 &&
                    point.Y + control.ActualHeight <= studio.ActualHeight + 1 &&
                    LayoutInformation.GetLayoutClip(control) == null, control.Name + " within compact window");
            }
            Click(studio.LibraryOpen);
            for (int i=0; i<1300 && studio.LibraryPanel.IsVisible && !studio.LibraryOpen.IsEnabled; ++i)
                await Task.Delay(20);
            Verify(!studio.LibraryPanel.IsVisible && studio.Clips.Items.Count == count + 1 && studio.ActiveClip == count,
                "load one clip · " + studio.LibraryStatus.Text);
            var loaded = new RigWorkshopDocument(studio.Data);
            var clip = loaded.Animation.Clips[count];
            Verify(clip.Name == Rig.Clips[ordinal] && clip.Channels.Length > 0 && clip.Error == null &&
                loaded.LevelOrdinal(count) == ordinal, "workshop owns the selected tracks");
            var a = loaded.Animation.Sample(clip, 0).Positions;
            var b = loaded.Animation.Sample(clip, clip.Duration * .45).Positions;
            Verify(a.Zip(b).Any(p => p.First.Zip(p.Second).Any(q => (q.First - q.Second).Length > .000001)),
                "animated mesh vertices move");
            Click(studio.Undo);
            Verify(studio.Data.SequenceEqual(baseline), "undo restores prior model");
            Click(studio.Redo);
            Verify(studio.Clips.Items.Count == count + 1, "redo retains imported tracks");
            Click(studio.Library);
            Verify(studio.LibraryItems.Items.Count == Rig.Clips.Length, "no duplicate after import");
            Click(studio.LibraryCancel);
        }
        finally { studio.CloseTest(); }
    }
}
