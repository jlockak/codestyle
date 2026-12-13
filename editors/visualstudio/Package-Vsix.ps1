param(
    [string]$Configuration = "Release",
    [string]$OutputPath = ""
)

$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projOut = Join-Path $scriptDir "CStyle.VisualStudio\bin\$Configuration\net472"
if (-not (Test-Path (Join-Path $projOut "CStyle.VisualStudio.dll"))) {
    dotnet build (Join-Path $scriptDir "CStyle.VisualStudio.sln") -c $Configuration | Out-Host
}

if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $OutputPath = Join-Path $scriptDir "dist\CStyle.VisualStudio.vsix"
}

$distDir = Split-Path -Parent $OutputPath
$staging = Join-Path $distDir "vsix-staging"
if (Test-Path $staging) { Remove-Item -Recurse -Force $staging }
New-Item -ItemType Directory -Path $staging | Out-Null

foreach ($file in @(
    "CStyle.VisualStudio.dll",
    "CStyle.VisualStudio.Core.dll",
    "CStyle.VisualStudio.pkgdef",
    "Commands.vsct"
)) {
    Copy-Item (Join-Path $projOut $file) (Join-Path $staging $file)
}
Copy-Item (Join-Path $scriptDir "CStyle.VisualStudio\source.extension.vsixmanifest") (Join-Path $staging "extension.vsixmanifest")

$contentTypes = @'
<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension="dll" ContentType="application/octet-stream" />
  <Default Extension="pkgdef" ContentType="text/plain" />
  <Default Extension="vsct" ContentType="application/xml" />
  <Default Extension="vsixmanifest" ContentType="text/xml" />
  <Default Extension="json" ContentType="application/json" />
</Types>
'@
$utf8 = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText((Join-Path $staging "[Content_Types].xml"), $contentTypes, $utf8)

$manifestJson = @'
{
  "id": "CStyle.VisualStudio.2F88E469",
  "version": "1.0.0",
  "type": "Vsix",
  "vsixId": "CStyle.VisualStudio.2F88E469",
  "extensionDir": "[installdir]\\Common7\\IDE\\Extensions\\CStyle",
  "files": [
    { "fileName": "/CStyle.VisualStudio.dll" },
    { "fileName": "/CStyle.VisualStudio.Core.dll" },
    { "fileName": "/CStyle.VisualStudio.pkgdef" },
    { "fileName": "/Commands.vsct" },
    { "fileName": "/extension.vsixmanifest" }
  ]
}
'@
[System.IO.File]::WriteAllText((Join-Path $staging "manifest.json"), $manifestJson, $utf8)

$catalogJson = @'
{
  "manifestVersion": "1.1",
  "info": {
    "id": "CStyle.VisualStudio.2F88E469,version=1.0.0",
    "manifestType": "Extension"
  },
  "packages": [
    {
      "id": "Component.CStyle.VisualStudio.2F88E469",
      "version": "1.0.0",
      "type": "Component",
      "extension": true,
      "dependencies": {
        "CStyle.VisualStudio.2F88E469": "1.0.0"
      }
    }
  ]
}
'@
[System.IO.File]::WriteAllText((Join-Path $staging "catalog.json"), $catalogJson, $utf8)

if (Test-Path $OutputPath) { Remove-Item -Force $OutputPath }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($staging, $OutputPath)
Remove-Item -Recurse -Force $staging
Write-Host "Packaged VSIX: $OutputPath"
