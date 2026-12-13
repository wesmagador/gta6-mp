$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Key = Join-Path $env:USERPROFILE ".ssh\id_vicemp_lxc"
$Target = "root@10.70.100.54"
$Version = if ($args.Count -ge 1 -and $args[0]) { $args[0] } else { "2.1" }

$LauncherSrc = if (Test-Path (Join-Path $Root "build\ViceMPLauncher.exe")) {
    Join-Path $Root "build\ViceMPLauncher.exe"
} else {
    Join-Path $Root "dist\ViceMPLauncher.exe"
}

Write-Host "Enviando servidor Linux e arquivos de update (v$Version) para $Target..."
ssh -i $Key -o BatchMode=yes $Target "mkdir -p /opt/vicemp/updates"
scp -i $Key -o BatchMode=yes (Join-Path $Root "dist\vicemp-server-linux") "${Target}:/opt/vicemp/vicemp-server.new"
scp -i $Key -o BatchMode=yes (Join-Path $Root "dist\ViceMP.asi") (Join-Path $Root "dist\ViceMP.ini") "${Target}:/opt/vicemp/updates/"
scp -i $Key -o BatchMode=yes $LauncherSrc "${Target}:/opt/vicemp/updates/ViceMPLauncher.exe"
$FriendZip = Join-Path $Root "dist\ViceMP_Amigo_v$Version.zip"
if (Test-Path $FriendZip) {
    scp -i $Key -o BatchMode=yes $FriendZip "${Target}:/opt/vicemp/updates/ViceMP_Amigo.zip"
}

ssh -i $Key -o BatchMode=yes $Target "printf '%s\n' '$Version' > /opt/vicemp/updates/version.txt && systemctl stop vicemp-server.service && mv -f /opt/vicemp/vicemp-server.new /opt/vicemp/vicemp-server && chmod 755 /opt/vicemp/vicemp-server && systemctl start vicemp-server.service && systemctl is-active vicemp-server.service"
Write-Host "Deploy concluido!"
