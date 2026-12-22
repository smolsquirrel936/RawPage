# tools/export-fidelity/word-open.ps1 -- guide case A-90 (`Stage8-SaveExport-Testing-Guide.md` §5.17), BY HAND on a
# machine with Word past its first run (`Stage8-SaveExport-Plan.md` §7, P-1): every `.docx` and `.rtf` given, opened by
# COM in the real Word with repair REFUSED (`OpenAndRepair` false, alerts off, read-only), and saved to PDF from there.
#
# WHAT IT JUDGES: that Word opens the file and asks nothing. Under automation with alerts off, a file Word would offer to
# repair either throws at `Documents.Open` or leaves Word waiting on a dialog nobody sees -- so EACH FILE IS OPENED IN A
# CHILD PROCESS OF ITS OWN, bounded at 60 s (§3.2's rule 1); one that does not answer in time is recorded `hung` (a prompt,
# or a Word that cannot finish), and the Word it started is ended. A Word the person had open before is never touched: only
# processes that appeared during the file's own run are ended.
#
# WHAT IT DOES NOT JUDGE (convention 19): how WELL Word reads the file -- that is score.py's, over our files, not Word's
# reading of them; and the page count Word reports is RECORDED beside the source's, never graded (A-90's Expect).
#
#   pwsh -NoProfile -File tools/export-fidelity/word-open.ps1 -Out <folder> <file.docx|file.rtf> ...
#
# Writes <folder>/<name>.<ext>.pdf and <folder>/word-open.json; prints one line per file and a summary; exit 0 when every
# file opened, 1 when one did not, 2 on a usage error.

# No parameter takes a POSITION: the files are the remaining arguments, and -One/-Pdf are the child's alone. Bound by
# position, the first two files filled -One and -Pdf, and the whole run became one child (found at A-90's first run).
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Out,
    [string]$One,
    [string]$Pdf,
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$Files
)

$ErrorActionPreference = 'Stop'

function Get-WordIds { @(Get-Process -Name WINWORD -ErrorAction SilentlyContinue | ForEach-Object { $_.Id }) }

# --- THE CHILD: one file, one Word -------------------------------------------------------------------------------------
if ($One) {
    if (-not $Pdf -or $Files) { Write-Output 'usage: -One <file> -Pdf <out.pdf>, and no other argument'; exit 2 }
    $result = [ordered]@{ file = $One; opened = $false; pages = $null; pdf = $null; error = $null }
    $word = $null
    $doc = $null
    try {
        $word = New-Object -ComObject Word.Application
        $word.Visible = $false
        $word.DisplayAlerts = 0                     # wdAlertsNone
        $word.AutomationSecurity = 3                # msoAutomationSecurityForceDisable
        # Documents.Open by NAMED arguments through IDispatch: PowerShell 7's COM binder refuses [Type]::Missing for the
        # positions between ("Missing parameter does not have a default value"), so the ones that matter are named and
        # the rest keep Word's defaults.
        $names = @('FileName', 'ConfirmConversions', 'ReadOnly', 'AddToRecentFiles', 'Visible', 'OpenAndRepair', 'NoEncodingDialog')
        $values = @([object]$One, $false, $true, $false, $false, $false, $true)
        $doc = $word.Documents.GetType().InvokeMember('Open', [Reflection.BindingFlags]::InvokeMethod, $null,
                                                      $word.Documents, [object[]]$values, $null, $null, [string[]]$names)
        $result.opened = $true
        $result.pages = $doc.ComputeStatistics(2)   # wdStatisticPages
        $doc.SaveAs2($Pdf, 17)                       # wdFormatPDF
        $result.pdf = $Pdf
    } catch {
        $result.error = $_.Exception.Message
    } finally {
        if ($doc) { try { $doc.Close(0) } catch {} }
        if ($word) { try { $word.Quit(0) } catch {} }
        if ($doc) { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($doc) }
        if ($word) { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($word) }
    }
    $result | ConvertTo-Json -Compress
    exit 0
}

# --- THE PARENT ----------------------------------------------------------------------------------------------------------
if (-not $Out -or -not $Files -or $Files.Count -eq 0) {
    Write-Output 'usage: word-open.ps1 -Out <folder> <file.docx|file.rtf> ...'
    exit 2
}
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$shell = (Get-Process -Id $PID).Path
$records = @()
$failed = 0
foreach ($file in $Files) {
    $full = (Resolve-Path -LiteralPath $file).Path
    $pdf = Join-Path (Resolve-Path -LiteralPath $Out).Path ((Split-Path -Leaf $full) + '.pdf')
    if (Test-Path -LiteralPath $pdf) { Remove-Item -LiteralPath $pdf -Force }
    $before = Get-WordIds
    $stdout = [IO.Path]::GetTempFileName()
    $child = Start-Process -FilePath $shell -ArgumentList @('-NoProfile', '-NonInteractive', '-File', "`"$PSCommandPath`"",
                                                           '-One', "`"$full`"", '-Pdf', "`"$pdf`"") `
                          -RedirectStandardOutput $stdout -WindowStyle Hidden -PassThru
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $done = $child.WaitForExit(60000)
    $seconds = [math]::Round($clock.Elapsed.TotalSeconds, 1)
    if (-not $done) {
        try { $child.Kill($true) } catch {}
        $record = [ordered]@{ file = $full; opened = $false; pages = $null; pdf = $null; error = 'hung: no answer in 60 s (a prompt?)' }
    } else {
        $text = (Get-Content -LiteralPath $stdout -Raw)
        try { $record = $text | ConvertFrom-Json } catch { $record = [ordered]@{ file = $full; opened = $false; error = "no answer: $text" } }
    }
    Remove-Item -LiteralPath $stdout -Force -ErrorAction SilentlyContinue
    # Any Word this file's run started and left: ended, and said.
    Start-Sleep -Milliseconds 500
    $left = @(Get-WordIds | Where-Object { $before -notcontains $_ })
    foreach ($id in $left) { try { Stop-Process -Id $id -Force } catch {} }
    $entry = [ordered]@{ file = $full; opened = [bool]$record.opened; pages = $record.pages; pdf = $record.pdf;
                         error = $record.error; seconds = $seconds; wordLeft = $left.Count }
    $records += $entry
    if (-not $entry.opened) { $failed++ }
    $state = if ($entry.opened) { "opened, $($entry.pages) page(s)" } else { "NOT OPENED -- $($entry.error)" }
    Write-Output ("{0}: {1} in {2} s{3}" -f (Split-Path -Leaf $full), $state, $seconds, $(if ($left.Count) { "; $($left.Count) Word left and ended" } else { '' }))
}
$records | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $Out 'word-open.json') -Encoding utf8
Write-Output ("word-open: {0} file(s); {1} opened; {2} not" -f $Files.Count, ($Files.Count - $failed), $failed)
exit $(if ($failed) { 1 } else { 0 })
