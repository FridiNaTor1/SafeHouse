using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const int ModRuntimeAncestorLimit = 8;

    private bool TryDiscoverModRuntimeCheckout()
    {
        if (!platformDeveloperMode || settings.NativeSourceDirectory is not null || nativeBuildCancellation is not null
            || checkoutDocuments.Values.Any(document => document.Dirty)) return false;

        var sources = ModRuntimeSources().ToArray();
        if (sources.Length == 0) return false;

        string?[] paths = [activeInstallation?.ManifestPath, activeInstallation?.DataDirectory,
            activeInstallation?.RuntimePath, AppContext.BaseDirectory];
        var checkout = FindModRuntimeCheckout(paths,
            source => sources.All(required => IsCompatibleModRuntimeSource(source, required)));
        return checkout is not null && LinkNativeCheckout(checkout, build: null);
    }

    private static string? FindModRuntimeCheckout(IEnumerable<string?> paths, Func<string, bool> matchesSources)
    {
        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var path in paths)
        {
            if (string.IsNullOrEmpty(path) || !Path.IsPathFullyQualified(path)) continue;
            var directory = Directory.Exists(path) ? path : Path.GetDirectoryName(path);
            if (directory is null) continue;

            DirectoryInfo? ancestor = new(directory);
            for (int depth = 0; depth < ModRuntimeAncestorLimit && ancestor is not null; depth++, ancestor = ancestor.Parent)
            {
                var candidate = ancestor.FullName;
                if (!visited.Add(candidate)) continue;
                if (IsModRuntimeCheckout(candidate, matchesSources)) return candidate;
                if (ModRuntimeBuildSource(candidate) is { } source && IsModRuntimeCheckout(source, matchesSources))
                    return source;
            }
        }
        return null;
    }

    private static bool IsModRuntimeCheckout(string root, Func<string, bool> matchesSources) =>
        File.Exists(Path.Combine(root, "CMakeLists.txt"))
        && File.Exists(Path.Combine(root, SafeHouseNativeBuild.TargetName, "CMakeLists.txt"))
        && matchesSources(root);

    private static string? ModRuntimeBuildSource(string directory)
    {
        if (!File.Exists(Path.Combine(directory, "CMakeCache.txt"))) return null;
        try
        {
            var source = SafeHouseNativeBuild.ReadConfiguration(directory).SourceDirectory;
            return string.Equals(Path.GetFileName(source), SafeHouseNativeBuild.TargetName, StringComparison.OrdinalIgnoreCase)
                ? Path.GetDirectoryName(source) : source;
        }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException
            or ArgumentException or NotSupportedException)
        {
            return null;
        }
    }
}
