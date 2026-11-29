$ErrorActionPreference = 'Stop'

if (Get-AppxPackage -Name 'Microsoft.AV1VideoExtension') {
    return
}

$bundle = $env:SHIKI_PLAYER_AV1_PACKAGE
$hash = (Get-FileHash -LiteralPath $bundle -Algorithm SHA256).Hash
if ($hash -ne '530FD860275BFEDD780B53DF3E58BD11854909EDE4A3E7A6F5DFC1E6816F2275') {
    exit 1
}

Add-AppxPackage -Path $bundle -Confirm:$false