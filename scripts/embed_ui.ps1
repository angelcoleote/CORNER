param(
    [string]$InputPath = "ui/index.html",
    [string]$OutputPath = "ui_asset.hpp"
)

$bytes = [System.IO.File]::ReadAllBytes((Resolve-Path $InputPath))
$sb = New-Object System.Text.StringBuilder ($bytes.Length * 5 + 256)
[void]$sb.AppendLine("#pragma once")
[void]$sb.AppendLine("#include <cstddef>")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("inline const unsigned char kUiHtmlBytes[] = {")

for ($i = 0; $i -lt $bytes.Length; $i++) {
    if ($i % 24 -eq 0) {
        [void]$sb.Append("    ")
    }
    [void]$sb.Append(("0x{0:x2}" -f $bytes[$i]))
    if ($i + 1 -lt $bytes.Length) {
        [void]$sb.Append(",")
    }
    if (($i + 1) % 24 -eq 0 -or $i + 1 -eq $bytes.Length) {
        [void]$sb.AppendLine("")
    }
}

[void]$sb.AppendLine("};")
[void]$sb.AppendLine("inline const std::size_t kUiHtmlSize = sizeof(kUiHtmlBytes);")

[System.IO.File]::WriteAllText($OutputPath, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
