using System.IO;

namespace SlySdk.Native;

internal static class GuestDoctor
{
    internal sealed record Report(string Compiler, string Linker, string Target, string Abi,
        string PackageSha256, GuestModuleReport Module, IReadOnlyDictionary<string,string> Inputs);

    // Exercise the same project, build and package reader as an author. No project,
    // game installation, mod library, grants or network connection are needed.
    internal static async Task<Report> Check(CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(TimeSpan.FromSeconds(60));
        using var tools = new GuestToolchain(starter:true);
        var temp = Directory.CreateTempSubdirectory("slyforge-check-");
        try
        {
            async Task<string> Version(string exe)
            {
                var text = await GuestBuild.Run(exe,temp.FullName,["--version"],limit.Token).ConfigureAwait(false);
                return text.Split(['\r','\n'],StringSplitOptions.RemoveEmptyEntries).First();
            }
            var compiler = await Version(tools.Compiler);
            var linker = await Version(tools.Linker);
            string file = GuestWorkspace.Create(Path.Combine(temp.FullName,"Kit test","Toolchain.slyn"));
            File.WriteAllText(Path.Combine(temp.FullName,"Kit test","src","probe.c"),
                "#include <sly/sdk.h>\n_Static_assert(sizeof(void*) == 4, \"wasm32 required\");\n" +
                "#if __has_include(\"../guest-inputs.json\")\n#error unexpected external input\n#endif\n");
            var project = ProjectArchive.Load(file);
            var workspace = GuestWorkspace.Load(project,file);
            var result = await GuestBuild.Build(workspace,project,limit.Token,_=>{}).ConfigureAwait(false);
            var info = GuestLibrary.InspectBuild(result);
            var module = result.Inspection;
            if (!module.Imports.Any(i=>i.Name=="sly_runtime_get_api_version") ||
                !module.Imports.Any(i=>i.Name=="sly_hud_set_message") || info.Abi != "0.1")
                throw new InvalidDataException("Unexpected API in the starter package.");
            return new(compiler,linker,"wasm32-unknown-unknown",info.Abi,result.Sha256,module,tools.Inputs);
        }
        finally { temp.Delete(true); }
    }
}
