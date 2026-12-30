using System.IO;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

internal static partial class SafeHouseNativeWorldProject
{
    internal static byte[] ReadEnvironmentReply(string path,int limit) => ReadFile(path,limit);

    // Stage only in the current editor's private directory. Never overwrite an
    // intervening native gesture. A reader sees either the old or the new file.
    internal static void ReplaceEditorAtmosphere(Game game,World world,string projectDirectory,
        byte[]? expected,byte[]? next,string conflict)
    {
        if (next!=null) CheckAtmosphere(game,world,next);
        string directory=CheckProjectDirectory(game,projectDirectory);
        if (!HasProjectDirectory(directory)) throw new DirectoryNotFoundException(directory);
        string file=AtmospherePath(directory,world);
        string parent=Path.GetDirectoryName(file)!;
        if (!HasProjectDirectory(parent) && next!=null)
        {
            Directory.CreateDirectory(parent);
            CheckLink(parent);
        }
        void CheckCurrent()
        {
            var current=ReadEditorAtmosphere(game,world,directory);
            if (!LevelAtmosphere.Same(expected,current)) throw new InvalidOperationException(conflict);
        }
        if (next==null)
        {
            CheckCurrent();
            if (expected!=null) File.Delete(file);
            return;
        }
        string temporary=Path.Combine(parent,"."+Guid.NewGuid().ToString("N")+".tmp");
        try
        {
            using (var stream=new FileStream(temporary,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                stream.Write(next);
            CheckCurrent();
            File.Move(temporary,file,overwrite:expected!=null);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }
}
