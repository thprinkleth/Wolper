<#
.SYNOPSIS
Compiles the HLSL a browser viewer's renderers ask D3DCompile for, with this Windows host's d3dcompiler_47.dll, into
the pack the viewer embeds at /d3d11/hlsl.pack (read by Hlsl.cpp).

.PARAMETER Requests
The JSON the viewer's request recorder wrote: one entry per D3DCompile call, with its key.

.PARAMETER Pack
Where to write the pack.
#>
param(
    [Parameter(Mandatory = $true)][string]$Requests,
    [Parameter(Mandatory = $true)][string]$Pack
)

$ErrorActionPreference = 'Stop'

if (-not ('WolperHlslBake' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class WolperHlslBake {
    [StructLayout(LayoutKind.Sequential)]
    struct Macro {
        public IntPtr Name;
        public IntPtr Definition;
    }

    [DllImport("d3dcompiler_47.dll", CallingConvention = CallingConvention.StdCall)]
    static extern int D3DCompile(byte[] source, UIntPtr size, [MarshalAs(UnmanagedType.LPStr)] string name, [In] Macro[] defines, IntPtr include,
        [MarshalAs(UnmanagedType.LPStr)] string entry, [MarshalAs(UnmanagedType.LPStr)] string target, uint flags1, uint flags2, out IntPtr code, out IntPtr errors);

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate IntPtr PointerOf(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate UIntPtr SizeOf(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate uint ReleaseOf(IntPtr self);

    static T Method<T>(IntPtr blob, int slot) where T : class {
        IntPtr table = Marshal.ReadIntPtr(blob);
        return Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(table, slot * IntPtr.Size), typeof(T)) as T;
    }

    static byte[] Take(IntPtr blob) {
        IntPtr data = Method<PointerOf>(blob, 3)(blob);
        int size = (int)Method<SizeOf>(blob, 4)(blob).ToUInt64();
        byte[] bytes = new byte[size];
        Marshal.Copy(data, bytes, 0, size);
        Method<ReleaseOf>(blob, 2)(blob);
        return bytes;
    }

    public static byte[] Compile(string source, string[] names, string[] definitions, string entry, string target, uint flags, out string error) {
        error = null;
        Macro[] macros = new Macro[names.Length + 1];
        try {
            for (int k = 0; k < names.Length; ++k) {
                macros[k].Name = Marshal.StringToHGlobalAnsi(names[k]);
                macros[k].Definition = Marshal.StringToHGlobalAnsi(definitions[k]);
            }
            byte[] text = Encoding.UTF8.GetBytes(source);
            IntPtr code, errors;
            int result = D3DCompile(text, (UIntPtr)text.Length, null, macros, IntPtr.Zero, entry, target, flags, 0, out code, out errors);
            if (errors != IntPtr.Zero) {
                byte[] message = Take(errors);
                if (result < 0) error = Encoding.UTF8.GetString(message).TrimEnd('\0');
            }
            if (result < 0 || code == IntPtr.Zero) {
                if (error == null) error = string.Format("D3DCompile failed: 0x{0:x8}", result);
                return null;
            }
            return Take(code);
        } finally {
            foreach (Macro macro in macros) {
                if (macro.Name != IntPtr.Zero) Marshal.FreeHGlobal(macro.Name);
                if (macro.Definition != IntPtr.Zero) Marshal.FreeHGlobal(macro.Definition);
            }
        }
    }
}
'@
}

$entries = Get-Content -LiteralPath $Requests -Raw -Encoding UTF8 | ConvertFrom-Json
$stream = [System.IO.MemoryStream]::new()
$writer = [System.IO.BinaryWriter]::new($stream)
$writer.Write([byte[]][char[]]'WD3P')
$writer.Write([uint32]$entries.Count)
$failed = 0
foreach ($entry in $entries) {
    $names = @($entry.defines | ForEach-Object { [string]$_[0] })
    $definitions = @($entry.defines | ForEach-Object { [string]$_[1] })
    $problem = $null
    $code = [WolperHlslBake]::Compile([string]$entry.source, [string[]]$names, [string[]]$definitions, [string]$entry.entry, [string]$entry.target, [uint32]$entry.flags, [ref]$problem)
    if ($null -eq $code) {
        Write-Host "HLSL $($entry.entry) ($($entry.target)) did not compile: $problem"
        $failed++
        $code = [byte[]]::new(0)
    }
    $writer.Write([System.UInt64]::Parse([string]$entry.key, [System.Globalization.NumberStyles]::HexNumber))
    $writer.Write([uint32]$code.Length)
    $writer.Write($code)
    $expressions = @($entry.expressions)
    $writer.Write([uint32]$expressions.Count)
    foreach ($expression in $expressions) {
        $bytes = [System.Text.Encoding]::UTF8.GetBytes([string]$expression)
        $writer.Write([uint32]$bytes.Length)
        $writer.Write($bytes)
    }
}
$writer.Flush()
[System.IO.File]::WriteAllBytes($Pack, $stream.ToArray())
Write-Host "Compiled $($entries.Count - $failed) of $($entries.Count) shaders into $Pack"
if ($failed) { exit 1 }
