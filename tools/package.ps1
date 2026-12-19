$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$release = Join-Path (Split-Path -Parent $PSScriptRoot) "release"
$names = @("standee.asi", "version.dll")
$target = Join-Path $release "酒鬼女神的酒诡_立牌替换盔甲架_Mod_v1.3.0.zip"
$temp = Join-Path $release ("standee-" + [Guid]::NewGuid().ToString("N") + ".tmp")
$encoding = [System.Text.Encoding]::UTF8
$zip = [System.IO.Compression.ZipFile]::Open($temp, [System.IO.Compression.ZipArchiveMode]::Create, $encoding)
try {
    foreach ($name in $names) {
        $source = Join-Path $release $name
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $zip, $source, $name, [System.IO.Compression.CompressionLevel]::Optimal)
    }
} finally {
    $zip.Dispose()
}
$zip = [System.IO.Compression.ZipFile]::OpenRead($temp)
try {
    if ($zip.Entries.Count -ne $names.Count) { throw "Wrong member count" }
    foreach ($name in $names) {
        $member = $zip.GetEntry($name)
        if (!$member) { throw "Missing $name" }
        $stream = $member.Open()
        try {
            $hash = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash
        } finally {
            $stream.Dispose()
        }
        if ($hash -ne (Get-FileHash -LiteralPath (Join-Path $release $name)).Hash) {
            throw "Archive mismatch $name"
        }
        Write-Output "Verified $name  $hash"
    }
} finally {
    $zip.Dispose()
}
Move-Item -LiteralPath $temp -Destination $target -Force
Get-Item -LiteralPath $target | Format-Table Name, Length
