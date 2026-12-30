using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Match the native class and OID in this edition, never a translated mission name or a PAL group number.
    private static SafeHouseWorldBridge.Group? MissionScriptOwner(SafeHouseWorldBridge.World index, int oid, string kind)
    {
        if (oid <= 0) return null;
        var owners = index.Groups.SelectMany(group => group.Objects
            .Where(item => item.Oid == oid && item.ClassName == kind).Select(_ => group)).Take(2).ToArray();
        return owners is [{ ScriptsPart.Length: > 0 } owner] ? owner : null;
    }

    private SafeHouseWorldBridge.Group? ChooseMissionSpliceGroup(Window owner, SafeHouseWorldBridge.World index,
        int mission, int? task)
    {
        var groups = index.Groups.Where(group => group.ScriptsPart.Length > 0)
            .OrderBy(group => group.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToArray();
        if (groups.Length == 0)
            throw new InvalidOperationException(T($"Geen Splice-scripts gevonden in {index.Code}.",
                $"No Splice scripts found in {index.Code}."));
        var taskGroup = MissionScriptOwner(index,task ?? 0,"TASK");
        var suggested = taskGroup ?? MissionScriptOwner(index,mission,"MISSION");
        var context = taskGroup != null ? T($"taak {task}", $"task {task}") : T($"missie {mission}", $"mission {mission}");
        var body = new DockPanel { Margin = new Thickness(14) };
        var dialog = new Window
        {
            Owner = owner, Icon = Icon, ShowInTaskbar = false, ShowActivated = ShowActivated,
            Title = T("Splice naar C++", "Splice to C++") + " · " + index.Code,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Content = body,
            Width = 480, Height = Math.Min(500, SystemParameters.WorkArea.Height), MinWidth = 350, MinHeight = 310,
            Background = (Brush)FindResource("Panel"), Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize
        };
        AutomationProperties.SetAutomationId(dialog, "MissionScriptPicker");
        var title = new TextBlock { Text = T("Kies een script uit dit level", "Choose a level script"),
            FontSize = 17, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0,0,0,4) };
        var hint = new TextBlock
        {
            Text = suggested == null
                ? T("Geen eenduidige scriptgroep gevonden. Kies zelf een groep.",
                    "No single matching script group was found. Choose a group.")
                : T($"De groep {suggested.DisplayName} bevat {context}. Je kunt ook een andere groep kiezen.",
                    $"The group {suggested.DisplayName} contains {context}. You can choose a different group."),
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted")
        };
        var search = new TextBox { Margin = new Thickness(0,3,0,7) };
        var searchLabel = new TextBlock { Text = T("Zoek op naam of groepsnummer", "Find by name or group number"),
            Margin = new Thickness(0,10,0,0) };
        AutomationProperties.SetName(search,searchLabel.Text);
        foreach (var child in new FrameworkElement[] {title,hint,searchLabel,search})
        {
            DockPanel.SetDock(child,Dock.Top);
            body.Children.Add(child);
        }
        var buttons = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0,10,0,0) };
        var cancel = new Button { IsCancel = true, Content = T("Annuleren", "Cancel") };
        var open = new Button { Content = T("Kies onderdeel…", "Choose part…"), Style = (Style)FindResource("Primary"),
            Margin = new Thickness(7,0,0,0), IsDefault = true, IsEnabled = false };
        buttons.Children.Add(cancel);
        buttons.Children.Add(open);
        DockPanel.SetDock(buttons,Dock.Bottom);
        body.Children.Add(buttons);
        var list = new ListBox { ItemTemplate = (DataTemplate)FindResource("ModTemplateLabel") };
        AutomationProperties.SetName(list,title.Text);
        body.Children.Add(list);
        var choices = groups.Select(g => new MissionRow<SafeHouseWorldBridge.Group>($"{g.Index}  ·  {g.DisplayName}",g)).ToArray();
        void Filter()
        {
            var query = search.Text.Trim();
            var matches = choices.Where(row => row.Label.Contains(query,StringComparison.CurrentCultureIgnoreCase)).ToArray();
            list.ItemsSource = matches;
            list.SelectedItem = matches.FirstOrDefault(row => row.Entry == suggested) ??
                (query.Length > 0 && matches.Length == 1 ? matches[0] : null);
            if (list.SelectedItem != null) list.ScrollIntoView(list.SelectedItem);
        }
        search.TextChanged += (_,_) => Filter();
        list.SelectionChanged += (_,_) => open.IsEnabled = list.SelectedItem != null;
        list.MouseDoubleClick += (_,e) =>
        {
            if (e.OriginalSource is DependencyObject item && ItemsControl.ContainerFromElement(list,item) is ListBoxItem)
                dialog.DialogResult = true;
        };
        open.Click += (_,_) => dialog.DialogResult = true;
        dialog.Loaded += (_,_) => { Filter(); search.Focus(); };
        return dialog.ShowDialog() == true && list.SelectedItem is MissionRow<SafeHouseWorldBridge.Group> row
            ? row.Entry : null;
    }
}
