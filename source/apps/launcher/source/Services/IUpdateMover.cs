using System.IO;

namespace ECS3DLauncher.Services;

public interface IUpdateMover
{
    // Moves a file or a directory without overwriting.
    void Move(string source, string destination);
}

public sealed class FileSystemUpdateMover : IUpdateMover
{
    // Directory.Move renames a directory symlink itself rather than following it.
    public void Move(string source, string destination)
    {
        if (Directory.Exists(source))
        {
            Directory.Move(source, destination);
        }
        else
        {
            File.Move(source, destination);
        }
    }
}