using System.IO.Compression;
using System.Text.Json;
using SlySdk.Native;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

// Supply GuestToolchainDirectory and GuestValidatorPath at build time for --export.
if (args.Length != 1 && !(args.Length == 2 && args[1] == "--export"))
    throw new ArgumentException("Regions <unused output folder> [--export]");
var root = Path.GetFullPath(args[0]);
if (Path.Exists(root)) throw new IOException("Choose a new test folder.");
var export = args.Length == 2;
if (export) { using var kit = new GuestToolchain(starter: true); }
string[] both = ["Europe", "USA"];
Require(ProjectArchive.Create("Test", "Tester", "").Regions.SequenceEqual(both), "New blank project");

// Use an existing file for runtime availability only. This test never starts a game.
var pal = new Game("pal", "", "Europe", Environment.ProcessPath, []);
var usa = new Game("usa", "", "USA", Environment.ProcessPath, []);
var missing = pal with { RuntimePath = null };
Require(SafeHouseInstallations.ForPlaytest(both, usa, [pal, usa], true) == usa, "Keep selected working USA edition");
Require(SafeHouseInstallations.ForPlaytest(both, missing, [missing, usa], true) == usa, "Fallback to USA");
Require(SafeHouseInstallations.ForPlaytest(both, null, [pal], false) == pal, "Only PAL available");
Require(SafeHouseInstallations.ForPlaytest(["Europe"], missing, [missing, usa], false) == missing,
    "Keep PAL data for an edition-bound project without a runtime");
Require(SafeHouseInstallations.ForPlaytest(["USA"], pal, [pal], true) == null, "Reject wrong edition");
Require(SafeHouseInstallations.ForPlaytest(both, null, [], true) == null, "Offline creation");

await Test("BasicCpp", path => GuestWorkspace.Create(path), both);
await Test("BasicC", path => GuestWorkspace.CreateC(path), both);
await Test("Camera", path => GuestWorkspace.Create(path, speedCamera: true), both);
await Test("Workshop", path => GuestWorkspace.Create(path, uiWorkshop: true), both);
ShaderPoints.Verify(root, both);
foreach (string edition in both)
    await Test("Only" + edition, path => GuestWorkspace.CreateC(path, region: edition), [edition]);

async Task Test(string name, Func<string, string> create, string[] expected)
{
    var file = create(Path.Combine(root, name, name + ".slyn"));
    var project = ProjectArchive.Load(file);
    var checkout = GuestWorkspace.Load(project, file);
    Require(project.Regions.SequenceEqual(expected), name + " checkout");
    checkout.Save(project, file);
    Require(ProjectArchive.Load(file).Regions.SequenceEqual(expected), name + " save");
    if (!export) return;
    var result = await GuestBuild.Build(checkout, project, CancellationToken.None, _ => { });
    var info = GuestLibrary.InspectBuild(result);
    Require(info.Regions.SequenceEqual(expected) && info.CameraRead == (name == "Camera") &&
        info.CameraWrite == (name == "Camera") && info.UiDraw == (name == "Workshop") && info.UiInput == (name == "Workshop"),
        name + " permissions and compatibility");
    Require(Directory.GetFiles(Path.GetDirectoryName(result.Package)!, "*.sly3mod").Length == 1, name + " single export");
    using var package = ZipFile.OpenRead(result.Package);
    using var metadata = package.GetEntry("mod.json")!.Open();
    using var doc = JsonDocument.Parse(metadata);
    var regions = doc.RootElement.GetProperty("regions").EnumerateArray().Select(value => value.GetString());
    Require(regions.SequenceEqual(expected) && package.GetEntry("binaries/main.wasm") is { Length: > 0 },
        name + " export " + string.Join(" / ", expected));
}

static void Require(bool ok, string detail)
{
    if (!ok) throw new InvalidDataException(detail);
    Console.WriteLine("PASS " + detail);
}
