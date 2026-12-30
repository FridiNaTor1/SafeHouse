using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;
using System.Windows.Threading;
using Entry = SlySdk.Native.AnimationCatalogWindow.Entry;
using MotionPackage = SlySdk.Native.ProjectArchive.MotionPackage;
using Payload = SlySdk.Native.MotionOverlay.Payload;
using Path = System.IO.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    // This route only reads the character index and the installed motion reader.
    // The full edit/export route runs separately in --smoke-rig-sources-game.
    private async Task SmokeAnimationCatalog(string output)
    {
        var games = installedGames.Where(g => g.Region is "Europe" or "USA").DistinctBy(g => g.Region).ToArray();
        CheckRigSource(games.Length > 0 && LevelMotions.Available, "missing local game or SlyMotionReader.exe");
        var cache = Path.Combine(output, "catalog-private");
        var report = new List<string>();
        SmokeMotionBundleGuards();
        report.Add("PASS · v1 single clip · v2 ordering, regions, parents, 64 clips and UTF-8 size limit");
        SmokeExactPackage(output);
        report.Add("PASS · v3 exact targets, regional IDs, identical payloads, conflicting offsets, compatibility");
        var full = Environment.GetCommandLineArgs().Contains("--catalog-all");
        foreach (var game in games)
        {
            var source = await Task.Run(() => SafeHouseCharacterIndex.Read(game with
                { Worlds = game.Worlds.Where(w => w.Code == "i_trainer").ToArray() }).Single(a => a.Group == "jt"));
            var picker = new AnimationCatalogWindow(this, game, game.Region == "USA", cache, CharacterName, source)
                { Width = 740, Height = 510 };
            int offset = -1;
            var drive = Dispatcher.InvokeAsync(async () =>
            {
                try
                {
                    await picker.Loading.WaitAsync(TimeSpan.FromSeconds(110));
                    var rows = picker.Results.Items.OfType<Entry>().Where(e => e.Clip != null).ToArray();
                    var (expected, skipped, slots, notices) = await LevelMotions.Catalog(game, source, cache, CancellationToken.None);
                    CheckRigSource(rows.Length > 10 && rows.Length == expected.Length &&
                        rows.Select(r => r.Clip!.Offset).Order().SequenceEqual(expected.Select(c => c.Offset).Order()) &&
                        picker.Levels.Items.Count == game.Worlds.Count + 1 && picker.Actors.Items.Count > 1 &&
                        (notices.Length == 0 || picker.Results.Items.OfType<Entry>().Count(r => r.Clip == null) == skipped),
                        "catalogue inventory · " + picker.Progress.Text + " · " + picker.Details.Text);
                    var chosen = rows.Single(r => r.Clip!.Id == 751 && r.Unique);
                    if (Environment.GetCommandLineArgs().Contains("--catalog-poses"))
                    {
                        var held = rows.Where(r => r.Clip!.Pose).ToArray();
                        CheckRigSource(held.Length > 0 && held.All(r => r.Number.EndsWith(" · Pose", StringComparison.Ordinal)),
                            "held pose labels");
                        picker.Search.Text = "pose";
                        CheckRigSource(picker.Results.Items.OfType<Entry>().Count(r => r.Clip?.Pose == true) == held.Length,
                            "held pose search");
                    }
                    offset = chosen.Clip!.Offset;
                    picker.Search.Text = "no matching motion";
                    CheckRigSource(picker.Results.Items.Count == 0 && !picker.OpenClip.IsEnabled && picker.Empty.IsVisible,
                        "empty animation search");
                    picker.Search.Text = "aseg 751";
                    CheckRigSource(picker.Results.Items.Count == 1 && Equals(picker.Results.SelectedItem,chosen),
                        "ASEG search must select the exact clip without a manual override");
                    if (source.Outfits.Length > 0)
                    {
                        picker.Outfits.SelectedIndex = 1;
                        picker.Search.Text = "ASEG 751 @" + offset;
                        CheckRigSource(picker.Outfits.SelectedIndex == 1 && Equals(picker.Results.SelectedItem,chosen),
                            "refining the search changed the selected outfit or clip");
                        picker.Outfits.SelectedIndex = 0;
                        picker.Search.Text = "aseg 751";
                    }
                    CheckRigSource(picker.OpenClip.IsEnabled && picker.Outfits.Items.Count == source.Outfits.Length + 1 &&
                        picker.Details.Text.Contains("@" + offset), "matching source and outfit");
                    RigBounds(picker, picker.Search, picker.Results, picker.Levels, picker.Actors, picker.Other,
                        picker.Outfits, picker.OpenClip, picker.Cancel);
                    CaptureValueForm(picker, output, $"catalog-{game.Region}.png");
                    report.Add($"PASS · {game.Region} · {source.Identity} · {rows.Length} clips · {skipped} skipped · {slots} joints · ASEG 751 @{offset}");
                    if (full)
                    {
                        picker.Search.Clear();
                        picker.Levels.SelectedIndex = picker.Actors.SelectedIndex = 0;
                        if (picker.Pause.IsEnabled)
                        {
                            ClickRigSource(picker.Pause);
                            ClickRigSource(picker.Pause);
                        }
                        await picker.Loading.WaitAsync(TimeSpan.FromMinutes(15));
                        var all = picker.Results.Items.OfType<Entry>().ToArray();
                        CheckRigSource(all.Count(e => e.Clip != null) > rows.Length &&
                            all.Select(r => r.Owner.World).Distinct().Count() > 1 && !picker.Pause.IsEnabled,
                            "all-level scan · " + picker.Progress.Text);
                        report.Add($"SCAN · {game.Region} · {picker.Progress.Text}");
                        foreach (var note in all.Where(e => e.Clip == null))
                            report.Add($"NOTICE · {note.Origin} · {note.State} · {note.Detail}");
                        picker.Results.SelectedItem = all.Single(e => e.Owner.Identity == source.Identity && e.Clip?.Offset == offset);
                    }
                    ClickRigSource(picker.OpenClip);
                }
                finally { if (picker.IsVisible) picker.Close(); }
            }, DispatcherPriority.Background);
            var opened = picker.ShowDialog();
            await drive.Task.Unwrap();
            CheckRigSource(opened == true && picker.Result is { } result && result.Actor.Identity == source.Identity &&
                result.Offset == offset, "catalogue returned the wrong source or record");
            if (Environment.GetCommandLineArgs().Contains("--catalog-variants"))
                await SmokeCatalogVariants(game, output, report);
            if (Environment.GetCommandLineArgs().Contains("--catalog-poses"))
                await SmokeCatalogPose(game, source, output, report);
        }
        File.WriteAllLines(Path.Combine(output, "catalog-pass.txt"), report);
    }

    private async Task SmokeCatalogPose(SafeHouseInstallations.Installation game, SafeHouseCharacterIndex.Actor actor,
        string output, List<string> report)
    {
        var oldCache = characterCacheRoot;
        try
        {
            characterCacheRoot = Path.Combine(output, "pose-private");
            var index = await LevelMotions.Catalog(game, actor, characterCacheRoot, CancellationToken.None);
            var row = index.Clips.Where(c => c.Pose && c.Id > 0 && c.Ticks > 1)
                .OrderByDescending(c => c.Ticks).ThenBy(c => c.Id).First();
            var choice = new RigSourcePicker.Choice(CharacterRigItem([actor]), game, actor, row.Offset);
            var editor = await PrepareRigSession(choice, CancellationToken.None);
            editor.Owner = this;
            try
            {
                editor.Show();
                await Dispatcher.Yield(DispatcherPriority.Background);
                var doc = new RigWorkshopDocument(editor.Data);
                var clip = doc.Animation.Clips[editor.ActiveClip];
                CheckRigSource(editor.SaveMotionMod.IsEnabled && clip.Name.EndsWith(" · Pose", StringComparison.Ordinal) &&
                    Math.Abs(clip.Duration * 60 * row.Rate - row.Ticks) < .02 && clip.Channels.Length > 0 &&
                    clip.Channels.All(c => c.Values.Length == row.Ticks + 1 && c.Values.All(v => v == c.Values[0])),
                    "held pose duration, samples and binding");
                var joint = editor.ActiveNode;
                var at = (float)(clip.Duration * .5);
                const GltfAnimation.ChannelPath axis = GltfAnimation.ChannelPath.Translation;
                var before = clip.Channels.FirstOrDefault(c => c.Node == joint && c.Path == axis);
                var value = before?.At(at) ?? doc.Rest(joint, axis);
                value.X += .02f;
                editor.StageNativeEdit(doc.SetKey(editor.ActiveClip, joint, axis, at, value, before?.Step ?? false),
                    editor.ActiveClip, joint, at, axis);
                var package = await editor.BuildMotionPackage(CancellationToken.None);
                CheckRigSource(package.Version is 1 or 3 && package.ClipIds.SequenceEqual([row.Id]) &&
                    package.TrackCount == 1, "single held pose edit");
                var path = Path.Combine(output, $"pose-{game.Region}-{package.Id}.sly3mod");
                package.Save(path);
                using var zip = ZipFile.OpenRead(path);
                using var motion = JsonDocument.Parse(zip.GetEntry(package.Entry)!.Open());
                var entry = package.Version == 1 ? motion.RootElement : motion.RootElement.GetProperty("motions")[0];
                CheckRigSource(zip.Entries.Count == 2 && entry.GetProperty("ticks").GetInt32() == row.Ticks &&
                    entry.GetProperty("tracks").GetArrayLength() == 1, "pose delta and original duration");
                report.Add($"PASS · {game.Region} · held ASEG {row.Id} @{row.Offset} · {row.Ticks} ticks × {row.Rate} · v{package.Version} · {package.Regions}");
            }
            finally { editor.CloseTest(); }
        }
        finally { characterCacheRoot = oldCache; }
    }

    private static void SmokeExactPackage(string output)
    {
        static string Hash(string value) => Convert.ToHexStringLower(
            System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(value)));
        static string Owner(bool pal)
        {
            var text = new string(pal ? 'P' : 'U', 100).ToCharArray();
            foreach (var offset in new[] {20,50})
                (pal ? "PAL clip" : "USA clip").CopyTo(0, text, offset + (pal ? 0 : 1), 8);
            return Hash(new string(text));
        }
        var pal = new MotionOverlay.Target("Europe", 3, 2, 72, 51, Owner(true));
        var usa = new MotionOverlay.Target("USA", 4, 5, 73, 51, Owner(false));
        var track = new MotionOverlay.Track(2, 0, "translation", false, [[0,0,0,0],[60,1,0,0]]);
        var payload = new Payload(1, 118, 60, 3, Hash("PAL clip"), [pal,usa], [track]);
        MotionOverlay.ExactTarget[] Pair(int extra) =>
            [new(pal,118,payload.Hash,20+extra),new(usa,112,Hash("USA clip"),21+extra)];
        var set = new MotionPackage([payload,payload], "Test", true, [Pair(0), Pair(30)]);
        var reversed = new MotionPackage([payload,payload], "Test", false, [Pair(30), Pair(0)]);
        CheckRigSource(set.Version == 3 && !set.OneEdition && set.Id == reversed.Id &&
            set.ClipIds.SequenceEqual([118,118]), "qualified variants");
        var local = new MotionPackage([payload with { Targets = [pal] }], "Test", true, [[Pair(0)[0]]]);
        CheckRigSource(local.OneEdition && local.Regions == "PAL" && local.Version == 3, "single qualified address");
        foreach (var conflicting in new[] { Pair(0), new[] { Pair(30)[0], Pair(0)[1] },
                     new[] { Pair(30)[0], Pair(30)[1] with { BodyOffset = 0 } } })
        {
            try { _ = new MotionPackage([payload,payload], "Test", true, [Pair(0),conflicting]); }
            catch (InvalidDataException) { continue; }
            throw new InvalidOperationException("Accepted conflicting motion variants.");
        }
        CheckRigSource(LevelMotions.EditionId(148063, "Europe", "USA") == 148055 &&
            LevelMotions.EditionId(148055, "USA", "Europe") == 148063 &&
            LevelMotions.EditionId(49864, "Europe", "USA") == 49864 &&
            LevelMotions.EditionId(51504, "Europe", "USA") == null &&
            LevelMotions.EditionId(140848, "Europe", "USA") == null, "reversible object map");
        set.Save(Path.Combine(output, "motion-exact-reference.sly3mod"));
    }

    private async Task SmokeCatalogVariants(SafeHouseInstallations.Installation game, string output,
        List<string> report)
    {
        var previousCache = characterCacheRoot;
        try
        {
            characterCacheRoot = Path.Combine(output, "variant-private");
            foreach (var (world, group, expected) in new[]
                { ("o_ext","npc_dingo",3), ("v_ext","v_lion_boss",4), ("p_island_map","npc_croc",2) })
            {
                var actor = await Task.Run(() => SafeHouseCharacterIndex.Read(game with
                    { Worlds = game.Worlds.Where(w => w.Code == world).ToArray() }).Single(a => a.Group == group));
                var catalog = await LevelMotions.Catalog(game, actor, characterCacheRoot, CancellationToken.None);
                var variants = catalog.Clips.GroupBy(c => c.Id).Where(g => g.Count() > 1).SelectMany(g => g).ToArray();
                CheckRigSource(variants.Length == expected && variants.All(c => c.References != null),
                    $"variant counts or reader metadata · {world} {group}");
                var seen = new HashSet<int>();
                foreach (var row in variants)
                {
                    var choice = new RigSourcePicker.Choice(CharacterRigItem([actor]), game, actor, row.Offset);
                    var editor = await PrepareRigSession(choice, CancellationToken.None);
                    editor.Owner = this;
                    try
                    {
                        editor.Show();
                        await Dispatcher.Yield(DispatcherPriority.Background);
                        CheckRigSource(editor.SaveMotionMod.IsEnabled && editor.MotionTarget.Text.Contains("@" + row.Offset),
                            "selected variant mismatch · " + editor.MotionTarget.Text);
                        var doc = new RigWorkshopDocument(editor.Data);
                        var clip = doc.Animation.Clips[editor.ActiveClip];
                        CheckRigSource(Math.Abs(clip.Duration * 60 * row.Rate - row.Ticks) < .02, "original timing");
                        var joint = editor.ActiveNode;
                        var at = (float)(clip.Duration * .37);
                        const GltfAnimation.ChannelPath axis = GltfAnimation.ChannelPath.Translation;
                        var prior = clip.Channels.FirstOrDefault(c => c.Node == joint && c.Path == axis);
                        var value = prior?.At(at) ?? doc.Rest(joint, axis);
                        value.X += .02f;
                        editor.StageNativeEdit(doc.SetKey(editor.ActiveClip, joint, axis, at, value, prior?.Step ?? false),
                            editor.ActiveClip, joint, at, axis);
                        var package = await editor.BuildMotionPackage(CancellationToken.None);
                        CheckRigSource(package.Version == 3 && package.ClipIds.SequenceEqual([row.Id]), "qualified single");
                        var file = Path.Combine(output, package.Id + ".sly3mod");
                        package.Save(file);
                        using var zip = ZipFile.OpenRead(file);
                        using var motion = JsonDocument.Parse(zip.GetEntry(package.Entry)!.Open());
                        using var manifest = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open());
                        var title = manifest.RootElement.GetProperty("name").GetString()!;
                        var edition = game.Region == "Europe" ? "PAL" : "USA";
                        CheckRigSource(title.Contains($"{edition} {row.Id} @{row.Offset}", StringComparison.Ordinal),
                            "manifest variant differs from the selected catalog record");
                        var data = motion.RootElement.GetProperty("motions")[0];
                        var targets = data.GetProperty("targets").EnumerateArray().ToArray();
                        var local = targets.Single(t => t.GetProperty("site").GetProperty("region").GetString() == game.Region);
                        CheckRigSource(zip.Entries.Count == 2 && data.GetProperty("ticks").GetInt32() == row.Ticks &&
                            local.GetProperty("aseg").GetInt32() == row.Id && seen.Add(local.GetProperty("bodyOffset").GetInt32()),
                            "unchanged timing and unique target");
                        if (installedGames.Any(g => g.Region != game.Region && g.Region is "Europe" or "USA"))
                            CheckRigSource(targets.Length == 2 && targets.All(t => t.GetProperty("aseg").GetInt32() ==
                                LevelMotions.EditionId(row.Id, game.Region, t.GetProperty("site").GetProperty("region").GetString()!)),
                                $"unverified second edition · {world} {group} ASEG {row.Id} @{row.Offset}");
                        report.Add($"PASS · {game.Region} · {world} {group} ASEG {row.Id} @{row.Offset} · {package.Regions}");
                    }
                    finally { editor.CloseTest(); }
                }
            }
        }
        finally { characterCacheRoot = previousCache; }
    }

    private static void SmokeMotionBundleGuards()
    {
        var target = new MotionOverlay.Target("Europe", 4, 2, 45, 52, new string('a',64));
        var track = new MotionOverlay.Track(1, 0, "translation", false, [[0,0,0,0],[1,1,0,0]]);
        var original = new Payload(1, 101, 2, 2, new string('b',64), [target, target with { Region = "USA" }], [track]);
        var second = original with { Aseg = 102 };
        var legacy = new MotionPackage(original, "Test", true);
        var first = new MotionPackage([original, second], "Test", true);
        var ordered = new MotionPackage([second, original], "Test", false);
        CheckRigSource(legacy.Bytes == MotionOverlay.Encode(original).Length && legacy.ClipIds.SequenceEqual([101]) &&
            first.Id == ordered.Id && first.Regions == "PAL + USA" && ordered.ClipIds.SequenceEqual([101,102]),
            "legacy and canonical package identity");
        var descriptors = Enumerable.Range(1,65).Select(i => original with { Aseg = i }).ToArray();
        CheckRigSource(new MotionPackage(descriptors[..64], "Test", false).ClipIds.Length == 64, "64 clips");
        Reject([], "empty");
        Reject(descriptors, "65 clips");
        Reject([original, original], "duplicate clip");
        Reject([original, second with { Targets = [target] }], "different regional bindings");
        Reject([original, second with { Slots = 1 }], "different skeletons");
        Reject([original, second with { Tracks = [track with { Parent = -1 }] }], "different parents");
        var reversed = original.Targets.Reverse().ToArray();
        Reject([original with { Targets = reversed }, second with { Targets = reversed }], "noncanonical order");
        var large = track with { Keys = Enumerable.Range(0, 2048).Select(i => new float[]
            { i / 1024f, 123.4567f, 234.5678f, 345.6789f }).ToArray() };
        Reject(descriptors[..24].Select(d => d with { Tracks = [large] }).ToArray(), "1 MiB UTF-8 limit");

        static void Reject(Payload[] values, string step)
        {
            try { _ = new MotionPackage(values, "Test", true); }
            catch (InvalidDataException) { return; }
            throw new InvalidOperationException("Accepted invalid motion package · " + step);
        }
    }

    private async Task<string> SmokeNativeMotionSet(RigWorkshop editor, string output, string region)
    {
        ClickRigSource(editor.Library);
        editor.LibraryScope.SelectedIndex = 2;
        CheckRigSource(editor.LibraryItems.Items.Count > 0, "missing second level clip");
        // Use the ordinary library and the first separately editable, decoded clip.
        // Unsupported rows are deliberately visible to creators.
        var candidates = editor.LibraryItems.Items.Cast<object>().Take(8).ToArray();
        foreach (var candidate in candidates)
        {
            editor.LibraryItems.SelectedItem = candidate;
            if (!editor.LibraryOpen.IsEnabled) continue;
            ClickRigSource(editor.LibraryOpen);
            await WaitRigSource(() => !editor.LibraryPanel.IsVisible || editor.LibraryOpen.IsEnabled,
                () => "second animation timeout · " + editor.LibraryStatus.Text, 50);
            if (!editor.LibraryPanel.IsVisible) break;
        }
        CheckRigSource(!editor.LibraryPanel.IsVisible && editor.SaveMotionMod.IsEnabled && editor.PosePanel.IsEnabled,
            "second animation · " + editor.LibraryStatus.Text + " · " + editor.MotionTarget.Text);
        var document = new RigWorkshopDocument(editor.Data);
        var active = document.Animation.Clips[editor.ActiveClip];
        var joint = editor.ActiveNode;
        var at = (float)(active.Duration * .37);
        const GltfAnimation.ChannelPath path = GltfAnimation.ChannelPath.Translation;
        var prior = active.Channels.FirstOrDefault(c => c.Node == joint && c.Path == path);
        var value = prior?.At(at) ?? document.Rest(joint, path);
        value.X += .02f;
        editor.StageNativeEdit(document.SetKey(editor.ActiveClip, joint, path, at, value, prior?.Step ?? false),
            editor.ActiveClip, joint, at, path);
        CheckRigSource(editor.SaveMotionSet.IsEnabled && editor.MotionCatalogButton.IsVisible, "bundle eligibility");
        var cancel = Dispatcher.InvokeAsync(() =>
        {
            var choice = editor.OwnedWindows.Cast<Window>().Single(w => w.IsVisible);
            try { CaptureValueForm(choice, output, "bundle-" + region + ".png"); }
            finally { choice.Close(); }
        }, DispatcherPriority.Background);
        ClickRigSource(editor.SaveMotionSet);
        await cancel;
        CheckRigSource(editor.SaveMotionSet.IsEnabled, "cancel lost the edits");
        var package = await editor.BuildMotionSet(CancellationToken.None);
        var file = Path.Combine(output, package.Id + ".sly3mod");
        package.Save(file);
        using var zip = ZipFile.OpenRead(file);
        using var manifest = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open());
        using var motion = JsonDocument.Parse(zip.GetEntry(package.Entry)!.Open());
        var clips = motion.RootElement.GetProperty("motions").EnumerateArray().ToArray();
        var regions = manifest.RootElement.GetProperty("regions").EnumerateArray().Select(e => e.GetString()).ToArray();
        CheckRigSource(zip.Entries.Count == 2 && package.Bytes == zip.GetEntry(package.Entry)!.Length &&
            package.Bytes <= MotionOverlay.MaxBytes && manifest.RootElement.GetProperty("motion_overlay").GetInt32() == 2 &&
            motion.RootElement.GetProperty("v").GetInt32() == 2 && clips.Length == 2 &&
            clips.Select(c => c.GetProperty("aseg").GetInt32()).SequenceEqual(package.ClipIds) && package.ClipIds.Contains(751) &&
            regions.Contains(region) && clips.All(c => c.GetProperty("v").GetInt32() == 1 &&
                c.GetProperty("tracks").GetArrayLength() > 0 &&
                c.GetProperty("targets").EnumerateArray().Select(t => t.GetProperty("region").GetString()).SequenceEqual(regions)),
            "v2 motion bundle contents");
        return $"PASS · {region} · v2 · ASEG {string.Join(" + ", package.ClipIds)} · {package.TrackCount} changed tracks · {package.Bytes} bytes · {package.Regions}";
    }
}
