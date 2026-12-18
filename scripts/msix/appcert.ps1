<#
  Run the Windows App Certification Kit on the Store package, as the Store
  does during certification, and say which tests did not pass.

      make msix
      powershell -ExecutionPolicy Bypass -File scripts\msix\appcert.ps1
      powershell -ExecutionPolicy Bypass -File scripts\msix\appcert.ps1 -Package <file.msix> -Report <report.xml>

  The kit marks each test as required or optional. A required test that fails
  makes this exit 1 and, on GitHub, is an error annotation. Anything else that
  is not a pass (a failed optional test, a warning) is only listed in the
  output: some of those fire on every Qt app (plain strings such as "cmd" or
  "reg" inside the DLLs), so annotating them would mark every release. The
  kit's full report is left at -Report (default: dist\appcert-report.xml).

  appcert.exe comes with the Windows SDK ("Windows App Certification Kit") and
  needs an elevated prompt.
#>
param([string]$Package, [string]$Report)
$ErrorActionPreference = 'Stop'

$repo = Resolve-Path (Join-Path $PSScriptRoot '..\..')
if (-not $Package) {
    $found = @(Get-ChildItem (Join-Path $repo 'dist') -Filter *.msix -ErrorAction SilentlyContinue)
    if ($found.Count -ne 1) {
        throw "Expected one .msix in dist\, found $($found.Count). Run 'make msix', or pass -Package."
    }
    $Package = $found[0].FullName
}
if (-not $Report) { $Report = Join-Path $repo 'dist\appcert-report.xml' }

# appcert wants full paths, and refuses to write over an existing report.
$Package = (Resolve-Path $Package).Path
$Report = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (Test-Path $Report) { Remove-Item -Force $Report }
New-Item -ItemType Directory -Force (Split-Path $Report) | Out-Null

$appcert = Get-Command appcert.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
if (-not $appcert) {
    $appcert = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\App Certification Kit\appcert.exe'
}
if (-not (Test-Path $appcert)) {
    throw "appcert.exe not found. Install the Windows SDK (winget install Microsoft.WindowsSDK.10.0.26100)."
}

# An annotation on GitHub, a plain line elsewhere.
function Say($level, $title, $text) {
    if ($env:GITHUB_ACTIONS) { "::${level} title=$title::$text" } else { "${level}: $title. $text" }
}

"Testing $Package"
$run = Start-Process -FilePath $appcert -Wait -PassThru -NoNewWindow -ArgumentList @(
    'test', '-appxpackagepath', "`"$Package`"", '-reportoutputpath', "`"$Report`"")
if (-not (Test-Path $Report)) {
    Say 'error' 'App Certification Kit' "appcert wrote no report (exit code $($run.ExitCode))."
    exit 1
}

# The verdict is read from the report: its overall result counts optional
# tests too, so it cannot tell a blocking failure from one that is not.
[xml]$xml = Get-Content $Report
$tests = @($xml.SelectNodes('//TEST'))
if ($tests.Count -eq 0) {
    Say 'error' 'App Certification Kit' 'The report lists no tests.'
    exit 1
}

$blocking = 0
foreach ($test in $tests) {
    $result = $test.RESULT.InnerText.Trim()
    $kind = if ($test.OPTIONAL -eq 'TRUE') { 'optional' } else { 'required' }
    '{0,-8} {1,-9} {2}' -f $result, $kind, $test.NAME
    if ($result -eq 'PASS') { continue }
    foreach ($message in $test.SelectNodes('MESSAGES/MESSAGE')) { "             $($message.TEXT)" }
    if ($result -eq 'FAIL' -and $kind -eq 'required') {
        $blocking++
        Say 'error' "App Certification Kit: $($test.NAME)" 'A required test failed; the Store would reject this package.'
    }
}

"Overall: $($xml.DocumentElement.OVERALL_RESULT), $($tests.Count) tests, $blocking blocking. Report: $Report"
if ($blocking -gt 0) { exit 1 }
