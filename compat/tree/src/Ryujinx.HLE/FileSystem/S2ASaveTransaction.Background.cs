using LibHac;
using System;
using System.Collections.Generic;
using System.IO;

namespace Ryujinx.HLE.FileSystem
{
    public sealed partial class S2ASaveTransaction
    {
        // Installed by the Android composition before mounting the first save.
        private static readonly HashSet<S2ASaveTransaction> _mounted = new();
        private readonly BackgroundWrites _background;

        private sealed class BackgroundWrites
        {
            internal readonly HashSet<WritableFile> Handles = new();
            internal readonly HashSet<string> Files = new(StringComparer.Ordinal);
            internal readonly HashSet<string> Directories = new(StringComparer.Ordinal);
            private static string Parent(string path) => Path.GetDirectoryName(path) ?? "/";

            internal void Wrote(WritableFile file, string path)
            {
                Handles.Add(file);
                Files.Add(path);
            }

            internal void Created(string path, bool directory)
            {
                (directory ? Directories : Files).Add(path);
                Directories.Add(Parent(path));
            }

            internal void Move(string from, string to)
            {
                // Rename and removal can affect dirty descendants of a directory as well.
                string prefix = from.TrimEnd('/') + "/";
                foreach (var set in new[] { Files, Directories })
                {
                    foreach (string path in new List<string>(set))
                    {
                        if (path != from && !path.StartsWith(prefix, StringComparison.Ordinal)) continue;
                        set.Remove(path);
                        if (to != null) set.Add(to + path[from.Length..]);
                    }
                }
                Directories.Add(Parent(from));
                if (to != null) Directories.Add(Parent(to));
            }

            internal void Clear() { Handles.Clear(); Files.Clear(); Directories.Clear(); }
        }

        // Drain the original buffered handles first. Sync the actual working files, including
        // files already closed by the guest, then their changed directory entries. Publication
        // of the next save version remains exclusively in the guest's Commit transaction.
        public static int FlushForBackground()
        {
            S2ASaveTransaction[] mounts;
            lock (_mounted) { mounts = new S2ASaveTransaction[_mounted.Count]; _mounted.CopyTo(mounts); }
            int failed = 0;
            foreach (var mount in mounts)
            {
                try
                {
                    lock (mount._lock)
                    {
                        BackgroundWrites dirty = mount._background;
                        foreach (var file in dirty.Handles) file.FlushWorking().ThrowIfFailure();
                        string working = Path.Combine(mount._dir, "1");
                        foreach (string file in dirty.Files)
                        {
                            int error = S2AHostFileSystem.SyncWorkingFile(HostPath(working, file));
                            if (error != 0) throw new IOException($"工作文件同步失败（errno {error}）");
                        }
                        foreach (string dir in dirty.Directories)
                        {
                            int error = Txn.SyncDirectory(HostPath(working, dir));
                            if (error != 0) throw new IOException($"工作目录同步失败（errno {error}）");
                        }
                        dirty.Clear();
                    }
                }
                catch (Exception e)
                {
                    failed++;
                    Red($"后台存档刷盘未完成：{e.Message}");
                }
            }
            return failed;
        }
    }
}
