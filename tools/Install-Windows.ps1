$ErrorActionPreference = 'Stop'
try {
    $manifest = Get-Content (Join-Path $PSScriptRoot 'manifest.json') -Raw | ConvertFrom-Json
    $version = [string]$manifest.nuke
    if ($version -notin @('15.1','17.0')) { throw 'Unsupported Nuke target in package.' }
    $candidates = @(Get-ChildItem -Path $env:ProgramFiles -Directory -Filter "Nuke${version}v*" -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match ('^Nuke' + [regex]::Escape($version) + 'v[0-9]+$') } |
        Sort-Object { [int]($_.Name -replace '^.*v','') } -Descending)
    $executable = $null
    foreach ($directory in $candidates) {
        $path = Join-Path $directory.FullName "Nuke$version.exe"
        if (Test-Path $path) { $executable = $path; break }
    }
    if (!$executable) {
        Add-Type -AssemblyName System.Windows.Forms
        $dialog = New-Object System.Windows.Forms.OpenFileDialog
        $dialog.Title = "Select your Nuke $version executable"
        $dialog.Filter = "Nuke $version|Nuke$version.exe"
        if ($dialog.ShowDialog() -ne 'OK') { throw 'Installation cancelled.' }
        $executable = $dialog.FileName
    }
    Write-Host "Installing with Nuke's built-in Python: $executable"
    # Nuke terminal mode uses the user's existing Nuke installation/licensing.
    & $executable -t (Join-Path $PSScriptRoot 'install.py') --package $PSScriptRoot --nuke-version $version
    if ($LASTEXITCODE) { throw "Nuke installer exited with code $LASTEXITCODE. See the output above." }
    Write-Host 'Installation complete. Restart Nuke.'
    exit 0
} catch {
    Write-Error $_ -ErrorAction Continue
    exit 1
}
