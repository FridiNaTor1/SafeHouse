namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    internal string? VehicleProject { get; private set; }

    private void DesignVehicle(LogicVehicleRequest? request = null)
    {
        if (busy || refreshing || drag != null || Owner is not MainWindow studio) return;
        try
        {
            (string Name, byte[] Glb)? model = null;
            if (Thing is { } item && Document.Assets.TryGetValue(item.Asset, out var glb))
                model = (item.Name, glb.ToArray());
            var picker = new LogicVehicleWindow(this, nl, studio.VehicleProjectFolder, Document.Author, model,
                studio.PlaytestShortcut, checkWrite);
            if (request != null) picker.Configure(request);
            if (MainWindow.WithAssistant(picker) != true || picker.CreatedFile is not { } path) return;

            // Closing runs the existing unsaved-graph prompt. Only a completed close
            // can switch the owner's active project. Cancelling leaves the copy on disk.
            void Handoff(object? sender, EventArgs e) => VehicleProject = path;
            Closed += Handoff;
            try { Close(); }
            finally { Closed -= Handoff; }
            if (VehicleProject == null)
                SetNotice(T("Kopie opgeslagen. Je kunt die later openen.", "Copy saved. You can open it later.") + " · " + path);
        }
        catch (Exception issue) when (issue is not OutOfMemoryException)
        {
            SetNotice(issue.Message, true);
            if (request != null) throw new StudioAiException(issue.Message);
        }
    }
}
