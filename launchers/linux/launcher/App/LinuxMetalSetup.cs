// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using System.Diagnostics;

namespace S2Arm.Launcher;

/// <summary>Linux 离线着色器设置：Darling 随 AppImage 带；Apple Metal Toolchain 由用户接受许可后一键下载。</summary>
public sealed partial class EnvironmentWindow
{
    private string L(string zh, string en) => language.StartsWith("zh", StringComparison.OrdinalIgnoreCase) ? zh : en;

    private Control LinuxMetalCard()
    {
        var panel = new StackPanel { Spacing = 8 };
        panel.Children.Add(Label(L("离线着色器", "Offline shaders"), 16));
        panel.Children.Add(new TextBlock
        {
            Text = L("出 iPhone 包时预先编好 Metal 着色器，首局不卡。需要一次下载 Apple 的 Metal Toolchain（约 672 MB，解压后约 240 MB），由 Apple 提供并受 Apple 许可约束。",
                     "Precompile Metal shaders while packing so the first launch does not stutter. This downloads Apple's Metal Toolchain (about 672 MB downloaded, about 240 MB installed) once; Apple provides it under Apple's licence."),
            FontSize = 13, Foreground = Brush.Parse("#A8A6A1"), TextWrapping = TextWrapping.Wrap
        });
        var status = new TextBlock { FontSize = 13, Foreground = Ink, TextWrapping = TextWrapping.Wrap };
        if (report is not null)
        {
            foreach (var check in report.Checks)
            {
                if (check.Id != "metal") continue;
                status.Text = B(check.Message);
                status.Foreground = check.Status == "ok" ? Ink : Brush.Parse("#F0C674");
                break;
            }
        }
        panel.Children.Add(status);
        var install = LinuxAction("metal.install", L("下载并安装离线着色器", "Download and install offline shaders"),
            () => ShowMetalLicense(status), !busy && !libraryBusy);
        install.HorizontalAlignment = HorizontalAlignment.Left;
        panel.Children.Add(install);
        return Card(panel);
    }

    /// <summary>Linux 专用按钮：文案是这一页自己的（不进共享登记表，免得只改 Windows 那边的文案表）。</summary>
    private Button LinuxAction(string id, string text, Action handler, bool enabled = true)
    {
        var button = new Button
        {
            Content = text, IsEnabled = enabled, Padding = new Thickness(16, 9),
            Background = Brush.Parse("#29292D"), Foreground = Ink, CornerRadius = new CornerRadius(8)
        };
        Avalonia.Automation.AutomationProperties.SetAutomationId(button, id);
        button.Click += (_, _) => handler();
        return button;
    }

    private void ShowMetalLicense(TextBlock status)
    {
        var window = new Window
        {
            Title = L("安装离线着色器", "Install offline shaders"),
            Width = 560, SizeToContent = SizeToContent.Height, CanResize = false, Background = Canvas, Foreground = Ink,
            WindowStartupLocation = WindowStartupLocation.CenterOwner
        };
        var body = new StackPanel { Spacing = 12, Margin = new Thickness(24) };
        body.Children.Add(Label(L("Apple Metal Toolchain", "Apple Metal Toolchain"), 18));
        body.Children.Add(new TextBlock
        {
            Text = L("下载内容来自 Apple 的 MetalToolchain 资产，受 Apple 的 Xcode / Apple SDK 许可约束。S2Arm 不随包分发这些二进制。继续即表示你已阅读并同意 Apple 的许可。",
                     "The download is Apple's MetalToolchain asset and is governed by Apple's Xcode / Apple SDK licence. S2Arm does not redistribute these binaries. Continuing means you have read and accept Apple's licence."),
            FontSize = 13, Foreground = Ink, TextWrapping = TextWrapping.Wrap
        });
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, HorizontalAlignment = HorizontalAlignment.Right };
        var cancel = LinuxAction("action.cancel", L("取消", "Cancel"), window.Close, true);
        var agree = LinuxAction("metal.agree", L("同意并下载", "Agree and download"), async () => { window.Close(); await InstallMetalAsync(status); }, true);
        buttons.Children.Add(cancel); buttons.Children.Add(agree);
        body.Children.Add(buttons);
        window.Content = body;
        window.ShowDialog(this);
    }

    private async Task InstallMetalAsync(TextBlock status)
    {
        var python = Path.Combine(paths.Runtime, "python", "bin", "python3");
        if (!File.Exists(python)) python = "python3";
        var script = Path.Combine(paths.Engine, "pack", "metal", "toolchain.py");
        if (!File.Exists(script))
        {
            status.Text = L("应用内置引擎缺少下载器，请安装最新版 S2Arm。", "The bundled engine has no downloader; install the latest S2Arm.");
            return;
        }
        status.Text = L("正在下载并解压…（约 672 MB，解压后约 240 MB）", "Downloading and unpacking… (about 672 MB downloaded, about 240 MB installed)");
        var info = new ProcessStartInfo(python)
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true,
            WorkingDirectory = paths.Engine, StandardOutputEncoding = System.Text.Encoding.UTF8, StandardErrorEncoding = System.Text.Encoding.UTF8
        };
        foreach (var argument in new[] { "-X", "utf8", script, "install", "--accept-license" }) info.ArgumentList.Add(argument);
        try
        {
            using var process = new Process { StartInfo = info };
            process.Start();
            var stdout = await process.StandardOutput.ReadToEndAsync();
            var stderr = await process.StandardError.ReadToEndAsync();
            await process.WaitForExitAsync();
            if (process.ExitCode != 0)
            {
                status.Text = L("安装失败：", "Install failed: ") + (stderr.Length > 0 ? stderr.Trim() : stdout.Trim());
                return;
            }
            status.Text = L("已安装：", "Installed: ") + stdout.Trim();
            await CheckAsync();
        }
        catch (Exception error)
        {
            status.Text = L("安装失败：", "Install failed: ") + error.Message;
        }
    }
}
