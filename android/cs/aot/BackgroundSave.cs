// SPDX-License-Identifier: Apache-2.0
using Ryujinx.HLE.FileSystem;
using System;
using S2A.Services;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace S2A.Android.Aot;

internal static class BackgroundSave
{
    // Save import can run before the game session installs its console tee.
    [ModuleInitializer]
    internal static void InstallDiagnostics() => SaveTransfer.DiagnosticLog = LogcatTee.WriteError;

    [UnmanagedCallersOnly(EntryPoint = "S2A_FlushWorkingSaves")]
    internal static int Flush()
    {
        try { return S2ASaveTransaction.FlushForBackground(); }
        catch (Exception error)
        {
            Console.Error.WriteLine($"后台存档刷盘未完成：{error.Message}");
            return -1;
        }
    }
}
