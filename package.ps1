# Builds the PKG of PS4 GPU Screen (SNES). The program (eboot.bin) is compiled in WSL by build.sh
# (into /root/gpuscreen-build); this script only makes the package (OpenOrbis PkgTool).
$ErrorActionPreference = 'Stop'
$TITLE      = 'GPU Screen SNES'
$VERSION    = '01.00'
$TITLE_ID   = 'GPUS00001'
$CONTENT_ID = 'IV0000-GPUS00001_00-GPUSCREENSNES000'
$here = $PSScriptRoot
$OO   = if ($env:OO_PS4_TOOLCHAIN) { $env:OO_PS4_TOOLCHAIN } else { 'C:\OpenOrbis' }
$env:OO_PS4_TOOLCHAIN = $OO
$TOOLS = "$OO\bin\windows"
$root = "$here\build\pkgroot"; $out = "$here\build\out"
function Step($msg) { Write-Host "`n=== $msg" -ForegroundColor Cyan }
function Run($exe, [string[]]$argv) { & $exe @argv; if ($LASTEXITCODE -ne 0) { throw "Echec : $exe (code $LASTEXITCODE)" } }
Remove-Item -Recurse -Force "$here\build" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $root, $out, "$root\sce_sys\about", "$root\sce_module" | Out-Null
$tmpWsl = (& wsl.exe -d Ubuntu-24.04 -- wslpath -a ($env:TEMP -replace '\\','/')).Trim()
& wsl.exe -d Ubuntu-24.04 -u root -- cp /root/gpuscreen-build/gpuscreen_eboot/eboot.bin "$tmpWsl/"
Move-Item "$env:TEMP\eboot.bin" "$root\eboot.bin" -Force
Copy-Item "$here\sce_sys\icon0.png" "$root\sce_sys\icon0.png"
Copy-Item "$OO\samples\hello_world\sce_sys\about\right.sprx" "$root\sce_sys\about\"
Copy-Item "$OO\samples\hello_world\sce_module\*.prx" "$root\sce_module\"
Step 'param.sfo et PKG'
Push-Location $root
try {
    $sfo = 'sce_sys/param.sfo'
    Run "$TOOLS\PkgTool.Core.exe" @('sfo_new', $sfo)
    foreach ($e in @(@('APP_TYPE','Integer','4','1'), @('APP_VER','Utf8','8',$VERSION), @('ATTRIBUTE','Integer','4','0'),
            @('CATEGORY','Utf8','4','gd'), @('CONTENT_ID','Utf8','48',$CONTENT_ID), @('DOWNLOAD_DATA_SIZE','Integer','4','0'),
            @('SYSTEM_VER','Integer','4','0'), @('TITLE','Utf8','128',$TITLE), @('TITLE_ID','Utf8','12',$TITLE_ID), @('VERSION','Utf8','8',$VERSION))) {
        Run "$TOOLS\PkgTool.Core.exe" @('sfo_setentry', $sfo, $e[0], '--type', $e[1], '--maxsize', $e[2], '--value', $e[3])
    }
    $files = Get-ChildItem -Recurse -File . | Where-Object { $_.Name -ne 'pkg.gp4' } |
        ForEach-Object { $_.FullName.Substring((Get-Location).Path.Length + 1).Replace('\', '/') } | Sort-Object
    function DirXml($path, $indent) {
        $xml = ''
        foreach ($d in (Get-ChildItem -Directory -LiteralPath $path | Sort-Object Name)) {
            $inner = DirXml $d.FullName ($indent + "`t")
            $xml += if ($inner) { "$indent<dir targ_name=`"$($d.Name)`">`n$inner$indent</dir>`n" } else { "$indent<dir targ_name=`"$($d.Name)`"></dir>`n" }
        }
        return $xml
    }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append("<?xml version=`"1.0`"?>`n<psproject xmlns:xsd=`"http://www.w3.org/2001/XMLSchema`" xmlns:xsi=`"http://www.w3.org/2001/XMLSchema-instance`" fmt=`"gp4`" version=`"1000`">`n")
    [void]$sb.Append("`t<volume>`n`t`t<volume_type>pkg_ps4_app</volume_type>`n`t`t<volume_id>PS4VOLUME</volume_id>`n")
    [void]$sb.Append("`t`t<volume_ts>$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')</volume_ts>`n")
    [void]$sb.Append("`t`t<package content_id=`"$CONTENT_ID`" passcode=`"00000000000000000000000000000000`" storage_type=`"digital50`" app_type=`"full`" />`n")
    [void]$sb.Append("`t`t<chunk_info chunk_count=`"1`" scenario_count=`"1`">`n`t`t`t<chunks>`n`t`t`t`t<chunk id=`"0`" layer_no=`"0`" label=`"Chunk #0`" />`n`t`t`t</chunks>`n")
    [void]$sb.Append("`t`t`t<scenarios default_id=`"0`">`n`t`t`t`t<scenario id=`"0`" type=`"sp`" initial_chunk_count=`"1`" label=`"Scenario #0`">0</scenario>`n`t`t`t</scenarios>`n`t`t</chunk_info>`n`t</volume>`n")
    [void]$sb.Append("`t<files img_no=`"0`">`n")
    foreach ($f in $files) { [void]$sb.Append("`t`t<file targ_path=`"$f`" orig_path=`"$f`" />`n") }
    [void]$sb.Append("`t</files>`n`t<rootdir>`n")
    [void]$sb.Append((DirXml (Get-Location).Path "`t`t"))
    [void]$sb.Append("`t</rootdir>`n</psproject>`n")
    [System.IO.File]::WriteAllText((Join-Path (Get-Location).Path 'pkg.gp4'), $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
    Write-Host "$($files.Count) fichiers dans le paquet"
    Run "$TOOLS\PkgTool.Core.exe" @('pkg_build','pkg.gp4', $out)
} finally { Pop-Location }
$pkg = Get-ChildItem "$out\*.pkg" | Select-Object -First 1
Copy-Item $pkg.FullName "$out\GPUScreen-SNES-v1.0.pkg"
Write-Host "`nPKG pret : $out\GPUScreen-SNES-v1.0.pkg  ($([math]::Round($pkg.Length/1MB,1)) Mo)" -ForegroundColor Green
