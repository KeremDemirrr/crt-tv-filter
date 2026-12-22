# CRT TV Filter - "Tam kapsama" kurulumu (Başlat menüsü, arama ve Alt+Tab da filtrelensin)
#
# Windows, bir pencerenin Başlat menüsünün üstünde durmasına yalnızca "uiAccess" programlara izin verir
# (ekran klavyesi gibi). Bunun şartı: program imzalı olmalı ve Program Files içinden çalışmalı.
# Bu betik (yönetici izniyle):
#   1. Programı "C:\Program Files\CRT TV Filter" klasörüne kopyalar
#   2. SADECE BU BİLGİSAYAR için bir kod imzalama sertifikası üretir ve güvenilen köklere ekler
#   3. Programı imzalar, ardından sertifikanın ÖZEL ANAHTARINI SİLER (bir daha hiçbir şey imzalanamaz)
# "kaldir.cmd" hepsini (sertifika dahil) geri alır.
param([switch]$Kaldir)
$ErrorActionPreference = 'Stop'

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
    $a = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($Kaldir) { $a += " -Kaldir" }
    Start-Process powershell -Verb RunAs -ArgumentList $a
    exit
}

$dir     = Join-Path $env:ProgramFiles 'CRT TV Filter'
$exe     = Join-Path $dir 'CRT.exe'
$subject = 'CN=CRT TV Filter (bu bilgisayar)'
$links   = @(
    (Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\CRT TV Filter.lnk'),
    (Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'CRT TV Filter.lnk'))

function Remove-Certs {
    foreach ($store in 'Cert:\LocalMachine\Root', 'Cert:\LocalMachine\My') {
        Get-ChildItem $store | Where-Object Subject -eq $subject | Remove-Item -Force
    }
}

try {
    Get-Process CRT, CRT-TV-Filter* -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 1
    # Program zorla kapatıldığı için imleçler boş kalmasın: imleç şemasını yeniden yükle
    Add-Type -Name Native -Namespace Crt -MemberDefinition '[DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint a, uint b, IntPtr c, uint d);'
    [void][Crt.Native]::SystemParametersInfo(0x57, 0, [IntPtr]::Zero, 0)

    if ($Kaldir) {
        Remove-Certs
        Remove-Item $links -Force -ErrorAction SilentlyContinue
        Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
        Write-Host 'Kaldırıldı (program, kısayollar ve sertifika).'
    } else {
        $source = Join-Path $PSScriptRoot 'CRT-uiaccess.exe'
        if (-not (Test-Path $source)) { throw "CRT-uiaccess.exe bulunamadı. Zip'in tamamını bir klasöre çıkarıp tekrar dene." }
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        Copy-Item $source $exe -Force
        Unblock-File $exe

        Remove-Certs
        $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subject `
            -CertStoreLocation Cert:\LocalMachine\My -NotAfter (Get-Date).AddYears(10)
        $cer = Join-Path $env:TEMP 'crt-tv-filter.cer'
        Export-Certificate -Cert $cert -FilePath $cer | Out-Null
        Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
        Remove-Item $cer
        $sig = Set-AuthenticodeSignature -FilePath $exe -Certificate $cert -HashAlgorithm SHA256
        # Özel anahtarı sil: sertifika artık yalnızca bu imzayı doğrulamaya yarar
        Remove-Item "Cert:\LocalMachine\My\$($cert.Thumbprint)" -DeleteKey -Force
        if ($sig.Status -ne 'Valid') { throw "İmzalama başarısız: $($sig.StatusMessage)" }

        $shell = New-Object -ComObject WScript.Shell
        foreach ($l in $links) {
            $s = $shell.CreateShortcut($l)
            $s.TargetPath = $exe
            $s.WorkingDirectory = $dir
            $s.Save()
        }
        Start-Process explorer.exe "`"$($links[1])`""   # yönetici olmadan başlat
        Write-Host 'Kuruldu ve açıldı. Sonra masaüstündeki "CRT TV Filter" kısayolundan açabilirsin.'
    }
} catch {
    Write-Host "HATA: $_" -ForegroundColor Red
}
Read-Host 'Kapatmak için Enter'
