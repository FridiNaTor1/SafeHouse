using System.ComponentModel;
using System.Diagnostics;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

internal sealed partial class StudioAssistant : Window
{
    private readonly MainWindow host;
    private readonly bool dutch;
    private readonly ChatGptPlanClient client;
    private readonly DispatcherTimer playback = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(1050) };
    private readonly List<(string Request,string Reply)> conversation = [];
    private StudioAiPlan? displayed;
    private StudioAiCanvas? preview;
    private int frame;
    private bool ready, closed, signingOut, applied;
    private int projectEpoch;
    private CancellationTokenSource? active;
    private string T(string nl, string en) => dutch ? nl : en;
    private static Visibility V(bool yes) => yes ? Visibility.Visible : Visibility.Collapsed;
    private bool Busy => active != null || signingOut;
    private bool Reviewing => !applied && displayed is { Steps.Count: >0 };

    internal StudioAssistant(MainWindow owner, bool isDutch, ChatGptPlanClient? account = null)
    {
        host = owner;
        dutch = isDutch;
        client = account ?? new ChatGptPlanClient(dutch);
        InitializeComponent();
        InitCompact();
        Owner = owner;
        var area = SystemParameters.WorkArea;
        MaxHeight = Math.Max(414, area.Height-10);
        MaxWidth = Math.Max(335, area.Width-10);
        Height = Math.Min(Height,MaxHeight);
        Width = Math.Min(Width,MaxWidth);
        Left = Math.Clamp(host.PointToScreen(new Point(host.ActualWidth,0)).X /
            VisualTreeHelper.GetDpi(host).DpiScaleX - Width - 12,area.Left, Math.Max(area.Left,area.Right-Width));
        Top = Math.Max(area.Top, area.Top+(area.Height-Height)/2);
        Title = T("AI-assistent • SlyForge Studio","AI assistant • SlyForge Studio");
        Heading.Text = T("AI-assistent","AI assistant");
        ContextButton.Content = T("Gedeelde info","Shared data");
        AppsTab.Content = T("Apps koppelen","Connect apps");
        DemoTab.Content = T("Lokale demo","Local demo");
        ConnectTitle.Text = T("Ontwerp met je ChatGPT-abonnement","Design with your ChatGPT plan");
        ConnectIntro.Text = T("Kies je account in de browser. Je ziet elke bewerking hier voordat je ze toepast.",
            "Choose your account in the browser. Review each change here before you apply it.");
        Connect.Content = T("Doorgaan met ChatGPT","Continue with ChatGPT");
        Grant.Content = T("Abonnement koppelen","Allow plan access");
        Disconnect.Content = T("Afmelden","Sign out");
        PlanLabel.Text = T("Via je ChatGPT-abonnement","Using ChatGPT plan");
        Manage.Content = T("Gebruik beheren","Manage usage");
        AppsTitle.Text = T("Codex, Claude Code en andere MCP-apps","Codex, Claude Code and other MCP apps");
        AppsIntro.Text = T("Blijf aangemeld in je eigen app. Open hier een tijdelijke verbinding voor dit project. Je beslist welke app mag meekijken en voorstellen sturen.",
            "Stay signed in to your app. Open a temporary connection for this project. You choose which app can read the context and suggest changes.");
        Format.ItemsSource = new[] { "Claude Code  ·  PowerShell 7.3+", "Codex  ·  PowerShell 7.3+", "MCP  ·  JSON", "Codex  ·  TOML" };
        Format.SelectedIndex = 0;
        CopyConfig.Content = T("Kopiëren","Copy");
        UseConfig.Text = T("Gebruik dit in de officiële app of start de opdracht in een vertrouwde, lege map. Sluiten van het venster stopt de verbinding. Je bestaande cliëntinstellingen blijven intact.",
            "Use in the official app or run the command in a trusted, empty folder. Closing this window ends the connection. Studio leaves your client settings intact.");
        RejectClient.Content = T("Weigeren","Decline");
        AllowClient.Content = T("Toestaan","Allow");
        DemoTitle.Text = T("Probeer het zonder account","Try it without an account");
        DemoIntro.Text = T("Bekijk een vooraf gemaakt voorbeeld voor je eigen project. Dezelfde controles en voorbeelden worden gebruikt bij een AI-voorstel.",
            "Try a built-in example on your project. AI proposals use the same checks and previews.");
        RunExample.Content = T("Voorbeeld afspelen","Play example");
        EmptyTitle.Text = T("Probeer deze opdracht","Try this request");
        UsePrompt.Content = T("Invoegen","Insert");
        OpenExample.Content = T("Demo bekijken","Preview demo");
        Discard.Content = T("Verwerpen","Discard");
        Apply.Content = T("Alles toepassen","Apply changes");
        ClearReview.Content = T("Verder","Continue");
        Revert.Content = T("Voorstel ongedaan maken","Undo proposal");
        Send.Content = T("Voorstel vragen","Request proposal");
        StartOver.Content = T("Nieuw gesprek","New chat");
        Stop.Content = T("Stoppen","Stop");
        Message.ToolTip = T("Schrijf je opdracht. Druk op Ctrl+Enter om te versturen.",
            "Write your request. Press Ctrl+Enter to send.");
        AutomationProperties.SetName(Message,Message.ToolTip.ToString());
        AutomationProperties.SetName(Models,T("ChatGPT-model","ChatGPT model"));
        AutomationProperties.SetName(Accounts,T("Geregistreerde aanmeldingen","Registered sign-ins"));
        AutomationProperties.SetName(Format,T("Type koppeling","Connection format"));
        AutomationProperties.SetName(Config,T("Lokale koppeling","Local connection"));
        Prev.ToolTip = T("Vorige stap","Previous step");
        Next.ToolTip = T("Volgende stap","Next step");
        AutomationProperties.SetName(Prev,Prev.ToolTip.ToString());
        AutomationProperties.SetName(Next,Next.ToolTip.ToString());
        WorkflowLabel.Text=T("Waar wil je aan werken?","What are you working on?");
        Destination.ItemsSource=new[]{T("Geopend project","Current project"),T("Nieuw level","New level"),
            T("Nieuw shaderproject","New shader project"),T("Nieuw model","New model"),
            T("Studio bedienen · editors en knoppen","Control Studio · editors and controls"),
            T("Nieuw HUD-project","New HUD project")};
        Destination.SelectedIndex=host.AiHasProject ? 0 : (int)AiTarget.Studio;
        AutomationProperties.SetName(Destination,WorkflowLabel.Text);
        SaveWork.Content=T("Opslaan","Save");
        TestWork.Content=T("Testen · ","Test · ")+host.PlaytestShortcut;
        ExportWork.Content=T("Exporteren…","Export…");
        InstallWork.Content=T("Naar SafeHouse…","To SafeHouse…");
        playback.Tick += (_,_) => ShowFrame(frame+1);
        ChatTab.IsChecked = true;
        ready = true;
        Loaded += (_,_) => { RefreshContext(); Render(); };
        Activated += (_,_) => { if (!Busy && !Reviewing) RefreshContext(); };
        Closing += Finish;
        Closed += (_,_) =>
        {
            closed = true;
            CancelOperation();
            ClearPlan();
            EndBridge();
            client.Dispose();
        };
    }

    private AiTarget Target => (AiTarget)Math.Max(0,Destination.SelectedIndex);
    private bool switching;
    private void DestinationChanged(object sender,SelectionChangedEventArgs args)
    {
        if (!ready || switching || closed) return;
        EndBridge();
        conversation.Clear();
        ClearPlan();
        RefreshContext();
        Render();
        Tell("");
    }

    private void RenderWorkflow()
    {
        Workflow.Visibility=V(!Reviewing && !Busy && pendingApproval==null);
        Destination.IsEnabled=bridge==null && !Busy && !Reviewing && host.AssistantScope==host;
        bool current=Target==AiTarget.Current;
        var caps=host.AiDelivery();
        DeliveryButtons.Visibility=V(current && caps.Hint.Length!=0);
        TestWork.Visibility=V(caps.Test);
        ExportWork.Visibility=V(caps.Package);
        InstallWork.Visibility=V(caps.Install);
        WorkflowHint.Text=ControlsStudio ? T(
            "Open editors, bouw logica en volg de stappen live. Je kunt pauzeren of stoppen.",
            "Open editors, build logic and follow each step live. Pause or stop at any time.") : current ? caps.Hint : T(
            "Beschrijf je idee. Na de preview kies je de naam en de locatie van een nieuwe map.",
            "Describe your idea. After previewing, choose a name and location for a new folder.");
        WorkflowHint.Visibility=V(WorkflowHint.Text.Length>0);
        Apply.Content=ControlsStudio ? T("Uitvoeren in Studio","Run in Studio") : current ? T("Alles toepassen","Apply changes") : T("Project maken…","Create project…");
    }

    private void Deliver(object sender,RoutedEventArgs args) => Safe(() =>
    {
        if (Busy || Reviewing || Target!=AiTarget.Current || pendingApproval!=null ||
            sender is not Button { Tag:string action }) return;
        host.AssistantDeliver(action);
        RefreshContext();
        Render();
    });

    private void RefreshContext()
    {
        if (closed) return;
        try
        {
            var ctx = host.AssistantContext(Target);
            ProjectLabel.Text = Target==AiTarget.Current ? T("Geopend project  ·  privé","Open project  ·  private")
                : Destination.SelectedItem?.ToString() ?? "";
            Example.Text = ctx.ExamplePrompt;
            RunExample.IsEnabled = ctx.Walkthrough != null;
            OpenExample.Visibility = V(RunExample.IsEnabled && DemoTab.IsChecked != true);
            UsePrompt.Visibility = V(ChatTab.IsChecked == true && client.CanUsePlan);
            EmptyTitle.Text = T("Probeer deze opdracht","Try this request");
        }
        catch (Exception ex)
        {
            ProjectLabel.Text = T("Geen actieve selectie","No active selection");
            EmptyTitle.Text = T("Aan de slag","Get started");
            Example.Text = Problem(ex);
            UsePrompt.Visibility = OpenExample.Visibility = Visibility.Collapsed;
            RunExample.IsEnabled = false;
        }
    }

    internal void ClearProject()
    {
        ++projectEpoch;
        switching=true;
        Destination.SelectedIndex=host.AiHasProject ? 0 : (int)AiTarget.Studio;
        switching=false;
        CancelOperation();
        EndBridge();
        if(!closed) SetCompact(false);
        conversation.Clear();
        Message.Clear();
        ClearPlan();
        if (!closed) Dispatcher.InvokeAsync(() => { if (!closed) { RefreshContext(); Render(); } },DispatcherPriority.Background);
    }

    internal void FocusComposer()
    {
        if (client.CanUsePlan && ChatTab.IsChecked == true) Message.Focus();
    }

    private void Render()
    {
        if (!ready || closed) return;
        RenderWorkflow();
        RememberChat();
        AutoCompact.Visibility=V(displayed?.Walk!=null);
        if (compact) MiniState();
        var chat = ChatTab.IsChecked == true;
        bool linked = client.IsConnected, authorized = client.CanUsePlan;
        var demo = DemoTab.IsChecked == true;
        ConnectCard.Visibility = V(chat && !linked && !Reviewing);
        Connected.Visibility = V(chat && linked && !Reviewing);
        AppsCard.Visibility = V(AppsTab.IsChecked == true && (!Reviewing || pendingApproval != null));
        DemoCard.Visibility = V(demo && !Reviewing);
        EmptyCard.Visibility = V(displayed == null && !Busy);
        Accounts.Visibility = V(!linked && client.Accounts.Count != 0);
        if (!linked)
        {
            string? choice = Accounts.SelectedItem as string;
            Accounts.ItemsSource = client.Accounts.Append(T("Ander account…","Another account…")).ToArray();
            Accounts.SelectedIndex = choice != null && client.Accounts.Contains(choice)
                ? client.Accounts.ToList().IndexOf(choice) : 0;
        }
        AccountName.Text = client.AccountLabel;
        Grant.Visibility = V(linked && !authorized);
        Models.Visibility = V(authorized);
        if (authorized)
        {
            Models.ItemsSource = client.Models;
            Models.SelectedValue = client.Model;
        }
        Composer.Visibility = V(chat && authorized && !Reviewing);
        Send.IsEnabled = !Busy && authorized && client.Models.Count > 0;
        Modes.IsEnabled = !Busy && !Reviewing && pendingApproval == null;
        Models.IsEnabled = Accounts.IsEnabled = Connect.IsEnabled = Grant.IsEnabled = Disconnect.IsEnabled =
            StartOver.IsEnabled = !Busy;
        Message.IsReadOnly = Busy;
        Disclosure.Text = chat ? T(
            "OpenAI krijgt je opdracht, de laatste drie beurten en de getoonde context met SDK-fragmenten. Bij een ongeldig voorstel kan Studio één correctie vragen. Bekijk Gedeelde info.",
            "OpenAI receives your request, the last three exchanges and the displayed context with SDK excerpts. Studio may request one correction for an invalid proposal. See Shared data.")
            : demo ? T("De demo draait lokaal. Er wordt niets verzonden.",
                "The demo runs locally. No data is sent.")
            : T("Na toestemming kan de gekoppelde app de projectcontext opvragen. Het gebruik valt onder de voorwaarden van die app.",
                "An approved app can request the project context. Your app’s usage terms apply.");
        Stop.Visibility = V(active != null);
        ReviewActions.Visibility = V(Reviewing && !walking);
        Revert.Visibility = V(displayed?.Walk==null);
        AfterApply.Visibility = V(applied);
        Discard.IsEnabled=!Busy;
        Apply.IsEnabled = Reviewing && !Busy;
        Thread.Visibility = V(displayed != null);
        LinkTools.Visibility = V(bridge != null);
        Bridge.Content = bridge == null ? T("Tijdelijke koppeling maken","Create temporary connection")
            : T("Koppeling stoppen","Stop connection");
    }

    private void ModeChanged(object sender, RoutedEventArgs e)
    {
        if (!ready || closed) return;
        if (sender != AppsTab) EndBridge();
        // Dismiss pending requests and clear the previous chat. Switching
        // providers must not remove Undo for an already applied project edit.
        // The host checks both the project session and the exact working copy.
        bool keepUndo = applied && displayed?.Walk == null;
        ClearPlan();
        applied = keepUndo;
        RefreshContext();
        Notice.Text = "";
        Render();
        BodyScroll.ScrollToHome();
    }

    private void Tell(string text, bool warn = false)
    {
        Notice.Foreground = (Brush)FindResource(warn ? "Warning" : "Muted");
        Notice.Text = text;
        Notice.ToolTip = text;
        if(compact) MiniState();
    }
    private string Problem(Exception error) => error switch
    {
        StudioAiException or ChatGptPlanException => error.Message,
        OperationCanceledException => T("Geannuleerd.","Cancelled."),
        _ => T("Deze stap is niet gelukt. Controleer het project en probeer opnieuw.",
            "This step could not finish. Check your project and retry.")
    };
    private void Safe(Action action)
    {
        try { action(); }
        catch (Exception ex) { Tell(Problem(ex),true); }
    }

    private async Task RunRequest(Func<CancellationToken,Task> run)
    {
        if (Busy || closed) return;
        using var cts = new CancellationTokenSource();
        active = cts;
        Render();
        try { await run(cts.Token); }
        catch (Exception ex)
        {
            if (!closed)
            {
                Tell(Problem(ex),true);
                if (ex is ChatGptPlanException { UsageLimit: true }) Manage.Style = (Style)FindResource("Primary");
            }
        }
        finally
        {
            active = null;
            if (!closed) { RefreshContext(); Render(); }
        }
    }

    private void CancelOperation() { active?.Cancel(); client.Cancel(); }
    private void CancelClick(object sender, RoutedEventArgs e) => CancelOperation();
    private async void ConnectClick(object sender, RoutedEventArgs e)
    {
        string? existing = Accounts.SelectedIndex >= 0 && Accounts.SelectedIndex < client.Accounts.Count
            ? client.Accounts[Accounts.SelectedIndex] : null;
        await RunRequest(async ct =>
        {
            Tell(T("Bevestig de aanmelding in je browser.","Confirm sign-in in your browser."));
            await client.ConnectAsync(existing,ct);
            ct.ThrowIfCancellationRequested();
            ShowPlanNotice();
        });
    }

    private async void GrantClick(object sender, RoutedEventArgs e) => await RunRequest(async ct =>
    {
        Tell(T("Keur het abonnementsgebruik goed in de browser.","Approve plan usage in the browser."));
        await client.EnablePlanAsync(ct);
        ct.ThrowIfCancellationRequested();
        ShowPlanNotice();
    });

    private void ShowPlanNotice()
    {
        if (closed) return;
        if (client.ShowWelcome)
        {
            MessageBox.Show(this,T(
                "Geschikt gebruik in deze app gaat via je ChatGPT-abonnement. Beheer je gebruik in de instellingen van ChatGPT.",
                "Eligible usage in this app uses your ChatGPT plan. Manage usage in your ChatGPT settings."),
                T("Je gebruikt je ChatGPT-abonnement","You’re using your ChatGPT plan"), MessageBoxButton.OK, MessageBoxImage.Information);
            client.AcknowledgeWelcome();
        }
        Tell(client.CanUsePlan ? T("Klaar om te ontwerpen.","Ready to design.") :
            T("Je bent aangemeld. Geef toestemming voor het gebruik van je abonnement.",
              "Signed in. Allow plan usage to continue."));
        if (client.RevocationUnconfirmed) RevocationNotice();
    }

    private void RevocationNotice() => Tell(T(
        "De lokale sessie is gewist. Controleer de intrekking in je ChatGPT-instellingen.",
        "The local session was cleared. Check disconnection in ChatGPT settings."),true);
    private void ModelChanged(object sender, SelectionChangedEventArgs e)
    {
        if (ready && !Busy && client.CanUsePlan && Models.SelectedValue is string slug)
            Safe(() => client.Model = slug);
    }
    private void ManageClick(object sender,RoutedEventArgs e) => Safe(() =>
    {
        using var process = Process.Start(new ProcessStartInfo(ChatGptPlanClient.UsageUrl) { UseShellExecute = true });
    });

    private async Task<bool> SignOut()
    {
        signingOut = true;
        CancelOperation();
        EndBridge();
        ClearPlan();
        conversation.Clear();
        Message.Clear();
        Tell(T("Bezig met afmelden…","Signing out…"));
        Render();
        try
        {
            bool ok = await client.DisconnectAsync();
            if (!ok) RevocationNotice(); else Tell(T("Afgemeld.","Signed out."));
            return ok;
        }
        catch { RevocationNotice(); return false; }
        finally { signingOut = false; Render(); }
    }

    private async void DisconnectClick(object sender, RoutedEventArgs e)
    {
        if (!Busy) await SignOut();
    }

    private async void Finish(object? sender, CancelEventArgs e)
    {
        if (closed || !client.IsConnected && !Busy) return;
        e.Cancel = true;
        if (signingOut) return;
        await Task.Yield();
        if (await SignOut() && !closed) Close();
    }

    private void ViewContext(object sender,RoutedEventArgs e) => Safe(() =>
    {
        var ctx = host.AssistantContext(Target);
        bool chat = ChatTab.IsChecked == true;
        var view = new Window { Owner=this, Title=T("Gedeelde info","Shared data"), Icon=Icon, Background=Background,
            Foreground=Foreground, WindowStartupLocation=WindowStartupLocation.CenterOwner,
            Width=Math.Min(670,MaxWidth), Height=Math.Min(600,MaxHeight), MinWidth=300, MinHeight=280, ShowInTaskbar=false };
        var layout = new DockPanel { Margin = new Thickness(14) };
        var text = new TextBlock { TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,0,0,8),
            Text = T("Controleer de gegevens hieronder. De sessiecode wisselt per aanvraag. Eigen levels kunnen de volledige tegelkaart en routes bevatten. Geen bestanden, aanmeldgegevens, broncode of spelbeelden worden toegevoegd.",
                "Check the data below. The revision changes per request. Custom levels can include the full map and patrols. Studio adds no files, credentials, source code or game images.") };
        DockPanel.SetDock(text,Dock.Top);
        layout.Children.Add(text);
        var body = new TextBox { AcceptsReturn=true, IsReadOnly=true, FontFamily=new FontFamily("Consolas"),
            Padding=new Thickness(9), TextWrapping=TextWrapping.Wrap, VerticalScrollBarVisibility=ScrollBarVisibility.Auto,
            Text = ctx.Instructions + "\n\n" + JsonSerializer.Serialize(
                JsonSerializer.Deserialize<JsonElement>(chat ? UserInput(ctx, Message.Text) : ctx.Context),
                new JsonSerializerOptions{WriteIndented=true}) };
        layout.Children.Add(body);
        view.Content=layout;
        view.PreviewKeyDown += (_,args) => { if (args.Key == Key.Escape) view.Close(); };
        view.ShowDialog();
    });

    private string UserInput(StudioAiRequest ctx,string prompt) => JsonSerializer.Serialize(new {
        editor = JsonSerializer.Deserialize<JsonElement>(ctx.Context),
        prior = conversation.TakeLast(3).Select(pair=>new {request=pair.Request, explanation=pair.Reply}),
        sdkReferences=ReferencesFor(prompt),
        assetMatches=Target==AiTarget.Current && host.AssistantHasScene(ctx)
            ? JsonSerializer.Deserialize<JsonElement?>(host.AssistantSearchAssets(prompt,0,8,localPrompt:true)) : null,
        request=prompt
    });

    private async void SendClick(object sender,RoutedEventArgs e) => await Request();
    private async void SendShortcut(object sender,KeyEventArgs e)
    {
        if (e.Key != Key.Enter || Keyboard.Modifiers != ModifierKeys.Control) return;
        e.Handled = true;
        if (!e.IsRepeat) await Request();
    }
    private void FillPrompt(object sender,RoutedEventArgs e)
    {
        if (Reviewing || Busy) return;
        Message.Text = Example.Text;
        Message.CaretIndex = Message.Text.Length;
        FocusComposer();
    }
    private void ResetChat(object sender,RoutedEventArgs e)
    {
        if (Reviewing || Busy) return;
        conversation.Clear();
        Message.Clear();
        ClearPlan();
        RefreshContext();
        Render();
        Tell(T("Gesprek gewist. Je project blijft behouden.","Chat cleared. Project changes remain."));
    }

    private Task Request()
    {
        var prompt = Message.Text.Trim();
        if (Busy || Reviewing || ChatTab.IsChecked != true || !client.CanUsePlan) return Task.CompletedTask;
        if (prompt.Length == 0)
        {
            Tell(T("Schrijf eerst wat je wilt maken.","Describe your change first."));
            return Task.CompletedTask;
        }
        return RunRequest(async ct =>
        {
            var ctx = host.AssistantContext(Target);
            ClearPlan();
            Tell(T("ChatGPT werkt aan een voorstel…","ChatGPT is preparing a proposal…"));
            var input=UserInput(ctx,prompt);
            var response=await client.GenerateAsync(ctx.Instructions,input,ct);
            ct.ThrowIfCancellationRequested();
            if (closed) return;
            var plan=await StudioPlanRepair.ValidateAsync(ctx,response,
                feedback=>client.GenerateAsync(ctx.Instructions,JsonSerializer.Serialize(new {
                    original=JsonSerializer.Deserialize<JsonElement>(input),repair=JsonSerializer.Deserialize<JsonElement>(feedback)}),ct),
                local=>Tell(local ? T("Sterkte afgerond. Controleer het voorstel.","Intensity rounded. Review the proposal.") :
                    T("Ik laat het voorstel één keer corrigeren en controleer het opnieuw…","Requesting one correction and validating it again…")),ct);
            if (closed) return;
            conversation.Add((prompt,plan.Summary));
            if (conversation.Count > 3) conversation.RemoveAt(0);
            Message.Clear();
            Present(plan,prompt,"ChatGPT");
        });
    }

    private void DemoClick(object sender,RoutedEventArgs e) => Safe(() =>
    {
        if (Reviewing || Busy) return;
        DemoTab.IsChecked = true;
        var ctx = host.AssistantContext(Target);
        if (ctx.Walkthrough == null) throw new StudioAiException(T("Open een eigen level, een scène of een shaderproject.",
            "Open a custom level, scene or shader project."));
        Present(ctx.Preview(ctx.Walkthrough),"",T("Lokaal voorbeeld","Built-in example"));
    });

    private void Present(StudioAiPlan plan,string request,string source)
    {
        ClearPlan();
        displayed=plan;
        Origin.Text=source;
        Question.Text=request;
        RequestBubble.Visibility=V(!string.IsNullOrEmpty(request));
        Reply.Text=plan.Summary;
        var hasSteps = plan.Steps.Count > 0;
        Timeline.Visibility=V(hasSteps);
        if (hasSteps)
        {
            Stage.Visibility=V(plan.Walk==null);
            if(plan.Walk==null) { preview = new StudioAiCanvas(dutch) { Height=224 }; Stage.Content = preview; }
            for (int i=0;i<plan.Steps.Count;i++)
            {
                var step = plan.Steps[i];
                var row = new Button { Tag=i+1, HorizontalContentAlignment=HorizontalAlignment.Stretch, MinHeight=34,
                    Padding=new Thickness(9,8,9,8), Margin=new Thickness(0,2,0,2) };
                var label = new TextBlock { Text=(i+1).ToString("00")+"    "+step.Review,
                    TextWrapping=TextWrapping.Wrap, LineHeight=19 };
                row.Content=label;
                AutomationProperties.SetName(row,label.Text);
                row.Click+=Navigate;
                Steps.Children.Add(row);
            }
            ShowFrame(0);
            if(plan.Walk==null && SystemParameters.ClientAreaAnimation) { playback.Start(); PlayLabel(); }
            else if (plan.Walk==null) ShowFrame(plan.Steps.Count);
        }
        Render();
        Tell(hasSteps && plan.Walk!=null ? T("Bekijk de stappen. Na je akkoord worden ze in de editor uitgevoerd.",
            "Review these steps. They will run in the editor after approval.") : hasSteps ? T("Voorbeeld op een kopie. Je project is nog niet gewijzigd.",
            "Preview on a copy. Your project is unchanged.") : "");
        Dispatcher.InvokeAsync(() => { if (!closed && displayed==plan) {
            if (hasSteps) Timeline.BringIntoView(new Rect(0,0,1,Math.Min(290,BodyScroll.ViewportHeight)));
            else Thread.BringIntoView();
        }},DispatcherPriority.Loaded);
    }

    private void Navigate(object sender,RoutedEventArgs e)
    {
        if (displayed is not { Steps.Count: >0 } plan) return;
        if(walking) return;
        if (sender==Play && !playback.IsEnabled)
        {
            if (frame==plan.Steps.Count) ShowFrame(0);
            playback.Start();
            PlayLabel();
            return;
        }
        playback.Stop();
        int next = sender==Next ? frame+1 : sender==Prev ? frame-1 :
            (sender is Button {Tag:int index} ? index : frame);
        ShowFrame(next);
    }
    private void PlayLabel()
    {
        Play.Content=playback.IsEnabled ? "Ⅱ" : "▶";
        Play.ToolTip=playback.IsEnabled ? T("Pauzeren","Pause") : T("Afspelen","Play");
        AutomationProperties.SetName(Play,Play.ToolTip.ToString());
    }
    private void ShowFrame(int index)
    {
        if (displayed is not { Steps.Count: >0 } plan) return;
        int n=plan.Steps.Count;
        frame=Math.Clamp(index,0,n);
        if (frame==n) playback.Stop();
        PlayLabel();
        Prev.IsEnabled=frame>0;
        Next.IsEnabled=frame<n;
        Counter.Text=frame==0 ? T("Vooraf","Before") : T($"Stap {frame} van {n}",$"Step {frame} of {n}");
        for (int k=0;k<Steps.Children.Count;k++)
        {
            var button=(Button)Steps.Children[k];
            button.BorderBrush=(Brush)FindResource(frame==k+1?"Warning":"Line");
            button.Background=(Brush)FindResource(frame==k+1?"Raised":"Panel");
        }
        var step=plan.Steps[Math.Max(frame-1,0)];
        preview?.ShowStep(frame==0 ? plan.Initial : step.Frame,step.Operation);
    }

    private void ApplyClick(object sender,RoutedEventArgs e) => Safe(() =>
    {
        if (displayed == null || !Reviewing || Busy) return;
        playback.Stop();
        if(displayed.Walk is { } walk) { _=WalkVisible(displayed,walk); return; }
        ShowFrame(displayed.Steps.Count);
        bool creating=Target!=AiTarget.Current;
        displayed.Apply();
        if (creating)
        {
            ClearPlan();
            RefreshContext();
            Render();
            BodyScroll.ScrollToHome();
            Tell(T("Project gemaakt. De volgende opdracht bewerkt je nieuwe project.",
                "Project created. Your next request edits the new project."));
            return;
        }
        applied = true;
        SetStatus("applied");
        Render();
        Workflow.BringIntoView();
        Tell(T("Toegepast in Studio. Sla op wanneer je klaar bent.",
            "Applied in Studio. Save when you are ready."));
        Disclosure.Text = T($"Je kunt het resultaat bewerken en in Studio met {host.PlaytestShortcut} testen.",
            $"You can edit the result and test it in Studio with {host.PlaytestShortcut}.");
    });
    private void RevertClick(object sender,RoutedEventArgs e) => Safe(() =>
    {
        if (!applied || Busy || displayed?.Walk!=null) return;
        host.UndoAssistantChange();
        SetStatus("undone");
        ClearPlan();
        RefreshContext();
        Render();
        Tell(T("Alle stappen zijn teruggedraaid.","All steps were undone."));
    });
    private void ClearPlan()
    {
        if (Reviewing) SetStatus("discarded");
        currentProposal = null;
        playback.Stop();
        displayed=null;
        applied=false;
        Steps.Children.Clear();
        preview?.Dispose();
        preview=null;
        Stage.Content=null;
        Reply.Text=Question.Text="";
    }
    private void DiscardClick(object sender,RoutedEventArgs e)
    {
        if(Busy) return;
        ClearPlan();
        RefreshContext();
        Render();
        Tell("");
        BodyScroll.ScrollToHome();
    }
}
