param([Parameter(Mandatory=$true)][string]$Scratch,[string]$Only="")
$ErrorActionPreference="Stop"
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs= & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(!$vs){throw 'Need MSVC'}
& (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
if($env:INCLUDE -notmatch '\\ucrt'){
    $kits=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'
    $ver=(Get-ChildItem -LiteralPath "$kits\Include" -Directory | Where-Object {Test-Path -LiteralPath "$($_.FullName)\ucrt\stddef.h"}| Sort-Object Name -Descending|Select-Object -First 1).Name
    foreach($part in 'um','shared','ucrt','winrt'){$env:INCLUDE+=";$kits\Include\$ver\$part"}
    foreach($part in 'um','ucrt'){$env:LIB+=";$kits\Lib\$ver\$part\x64"}
}

$project=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$root=Join-Path (Resolve-Path $Scratch).Path ("r12-"+[guid]::NewGuid().ToString('N').Substring(0,12))
$plugins=Join-Path $root 'ScriptHookVI\plugins'
[void](New-Item -Path $plugins -ItemType Directory -Force)
$flags=@('/nologo','/std:c++20','/permissive-','/EHsc','/utf-8','/W4','/WX','/MT','/O2','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN','/D_CRT_SECURE_NO_WARNINGS','/DUNICODE','/D_UNICODE',"/I$project\sdk\include","/I$project\src","/I$project\third_party\vise\include")
function Build-R12Case([string]$Case,[string]$Out,[string[]]$Additional=@()){
    & cl.exe @flags "/Fe:$Out" @Additional "$PSScriptRoot\$Case.cpp" /link '/INCREMENTAL:NO' 'ole32.lib' 'user32.lib' 'gdi32.lib'
    if($LASTEXITCODE){throw "$Case did not compile ($LASTEXITCODE)"}
}
function Invoke-R12Case([string]$Case,[string[]]$Options=@()){
    Write-Output "RUN $Case"
    & "$root\$Case.exe" @Options
    if($LASTEXITCODE){throw "$Case failed ($LASTEXITCODE)"}
}
$cases=@(Get-ChildItem -LiteralPath $PSScriptRoot -Filter '*_test.cpp' -File | Sort-Object Name)
if($Only -and $Only -notin @('abi') -and !($cases.BaseName -match $Only)){throw "No matching tests for '$Only'"}
Push-Location $root
try{
    if(!$Only -or $Only -eq 'abi'){
        Build-R12Case 'abi_prefix' "$root\abi_prefix.exe" @("/I$PSScriptRoot\reference")
        Invoke-R12Case 'abi_prefix'
    }
    foreach($file in $cases){
        $n=$file.BaseName
        if($Only -and $n -notmatch $Only){continue}
        $more=@()
        if($n -eq 'manifests_test'){$more+=("$project\src\core\plugin_plan.cpp")}
        if($n -in @('backend_draw_test','layers_test')){$more+=("$project\src\engine\draw.cpp")}
        Build-R12Case $n "$root\$n.exe" $more
        if($n -eq "manifests_test"){
            $tree=Join-Path $root 'fixture-plan'
            [void](New-Item -Path $tree -ItemType Directory -Force)
            Get-ChildItem -LiteralPath "$PSScriptRoot\fixtures" -File -Filter '*.shvi.json' | ForEach-Object {
                Copy-Item -LiteralPath $_.FullName -Destination $tree
                [IO.File]::WriteAllText((Join-Path $tree ($_.Name -replace '\.shvi\.json$','.asi')),'inert fixture')
            }
            Invoke-R12Case $n @($tree)
        }
        elseif($n -eq "config_test"){ Invoke-R12Case $n @($root) }
        elseif($n -eq "audio_test"){
            foreach($f in @("silent.wav","float.wav")){
                $float=$f -eq "float.wav"
                $bytes=if($float){4}else{2}
                $mode=if($float){3}else{1}
                $stream=[IO.BinaryWriter]::new([IO.File]::Create((Join-Path $root $f)))
                try {
                    $stream.Write([Text.Encoding]::ASCII.GetBytes("RIFF"))
                    $stream.Write([int](36+44100*$bytes))
                    $stream.Write([Text.Encoding]::ASCII.GetBytes("WAVEfmt "))
                    $stream.Write([int]16);$stream.Write([int16]$mode);$stream.Write([int16]1)
                    $stream.Write([int]44100);$stream.Write([int](44100*$bytes))
                    $stream.Write([int16]$bytes);$stream.Write([int16](8*$bytes))
                    $stream.Write([Text.Encoding]::ASCII.GetBytes("data"))
                    $stream.Write([int](44100*$bytes))
                    $stream.Write([byte[]]::new(44100*$bytes))
                } finally { $stream.Dispose() }
            }
            Invoke-R12Case $n @($root,'silent.wav','float.wav')
        }else{Invoke-R12Case $n}
    }
}finally{Pop-Location}
