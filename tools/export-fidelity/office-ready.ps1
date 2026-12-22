# tools/export-fidelity/office-ready.ps1 -- is the installed Office READY to be automated (`Stage8-SaveExport-Plan.md` §7,
# P-1), asked before any work that starts Word, Excel or PowerPoint (Stage 8 T15's Word runs, T16's Excel and PowerPoint),
# so a program waiting on a dialog nobody sees is found here, in a bounded probe, and never in the middle of a run.
#
# WHAT IT JUDGES, per program: started by COM, hidden, alerts off, in a CHILD PROCESS of its own bounded at 60 s; a blank
# document made, one line of text put in it, saved as the program's own format (.docx, .xlsx, .pptx), closed, opened again
# read-only and the text read back, then quit. READY means all of that finished in time. A first-run prompt, a licence
# agreement or an activation dialog leaves the program waiting on a window automation cannot see, so the child does not
# answer and is recorded HUNG; a program in reduced-functionality mode (not activated) refuses the save, and is recorded
# NOT READY with its own message. Version and build are printed.
#
# WHAT IT NEVER DOES: touch a program the person has open. PowerPoint is single-instance -- automating it while it is open
# attaches to the person's copy, and quitting would close their work -- so a program whose process is already running is
# SKIPPED and said, not probed (close it and run again). After each probe only the processes that appeared during it are
# ended. Its files go under -Out, nowhere else.
#
# WHAT IT DOES NOT JUDGE (convention 19): how well a program converts or opens OUR files -- that is word-open.ps1's and
# score.py's; nor whether a dialog would appear on a VISIBLE start, which no automation can see.
#
#   pwsh -NoProfile -File tools/export-fidelity/office-ready.ps1 -Out <folder> [-Apps Word,Excel,PowerPoint] [-Seconds 60]
#   ... -PlantHang      the control: each child sleeps past the bound instead of probing; every program must read HUNG
#
# Writes <folder>/office-ready.json; prints one line per program and a summary. Exit 0 when every program asked for is
# ready, 1 when one is not (hung, refused, or skipped because it is open), 2 on a usage error.

[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Out,
    [string[]]$Apps = @('Word', 'Excel', 'PowerPoint'),
    [int]$Seconds = 60,
    [switch]$PlantHang,
    [string]$One,
    [string]$Folder
)

$ErrorActionPreference = 'Stop'
$processName = @{ Word = 'WINWORD'; Excel = 'EXCEL'; PowerPoint = 'POWERPNT' }
$progId = @{ Word = 'Word.Application'; Excel = 'Excel.Application'; PowerPoint = 'PowerPoint.Application' }
$text = 'RawPage office-ready probe'

function Get-ProcessIds([string]$name) { @(Get-Process -Name $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Id }) }

function Invoke-Named($target, [string]$method, [string[]]$names, [object[]]$values) {
    # Named arguments through IDispatch: PowerShell 7's COM binder refuses [Type]::Missing for skipped positions. Every
    # value must be a PLAIN .NET value: a cmdlet's output (Join-Path's) is wrapped in a PSObject, which Word's IDispatch
    # refuses as DISP_E_TYPEMISMATCH -- the probe's first run, 2026-12-23 -- so each path is cast to [string].
    $target.GetType().InvokeMember($method, [Reflection.BindingFlags]::InvokeMethod, $null, $target, $values, $null, $null, $names)
}

function Release($o) { if ($o) { try { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($o) } catch {} } }

# --- THE CHILD: one program -------------------------------------------------------------------------------------------
if ($One) {
    if (-not $Folder) { Write-Output 'usage: -One <program> -Folder <dir>'; exit 2 }
    if ($PlantHang) { Start-Sleep -Seconds ($Seconds + 30); exit 0 }    # the control: never answers in time
    $r = [ordered]@{ app = $One; ready = $false; version = $null; build = $null; saved = $null; readBack = $null; error = $null }
    $app = $null; $doc = $null
    try {
        $app = New-Object -ComObject $progId[$One]
        $r.version = [string]$app.Version
        $r.build = try { [string]$app.Build } catch { $null }
        switch ($One) {
            'Word' {
                $app.Visible = $false
                $app.DisplayAlerts = 0
                $path = [string](Join-Path $Folder 'probe.docx')
                $doc = $app.Documents.Add()
                $doc.Content.Text = $text
                $doc.SaveAs2($path, 16)                           # wdFormatDocumentDefault
                $doc.Close(0); Release $doc; $doc = $null
                $doc = Invoke-Named $app.Documents 'Open' @('FileName', 'ReadOnly', 'AddToRecentFiles', 'Visible', 'OpenAndRepair') `
                                    @([object]$path, $true, $false, $false, $false)
                $r.readBack = ([string]$doc.Content.Text).Trim()
            }
            'Excel' {
                $app.Visible = $false
                $app.DisplayAlerts = $false
                $path = [string](Join-Path $Folder 'probe.xlsx')
                $doc = $app.Workbooks.Add()
                $doc.Worksheets.Item(1).Range('A1').Value2 = $text
                $doc.SaveAs($path, 51)                            # xlOpenXMLWorkbook
                $doc.Close($false); Release $doc; $doc = $null
                $doc = Invoke-Named $app.Workbooks 'Open' @('Filename', 'UpdateLinks', 'ReadOnly', 'AddToMru') @([object]$path, 0, $true, $false)
                $r.readBack = [string]$doc.Worksheets.Item(1).Range('A1').Value2
            }
            'PowerPoint' {
                $app.DisplayAlerts = 1                            # ppAlertsNone (PowerPoint refuses Visible = false)
                $path = [string](Join-Path $Folder 'probe.pptx')
                $doc = $app.Presentations.Add(0)                  # WithWindow: msoFalse
                $slide = $doc.Slides.Add(1, 12)                   # ppLayoutBlank
                $box = $slide.Shapes.AddTextbox(1, 50, 50, 400, 50)
                $box.TextFrame.TextRange.Text = $text
                Release $box; Release $slide
                $doc.SaveAs($path, 24)                            # ppSaveAsOpenXMLPresentation
                $doc.Close(); Release $doc; $doc = $null
                $doc = $app.Presentations.Open($path, -1, 0, 0)  # ReadOnly, not Untitled, no window
                $r.readBack = [string]$doc.Slides.Item(1).Shapes.Item(1).TextFrame.TextRange.Text
            }
        }
        $r.saved = $path
        $r.ready = ($r.readBack -eq $text)
        if (-not $r.ready) { $r.error = "read back '$($r.readBack)', not what was saved" }
    } catch {
        $r.error = $_.Exception.Message
    } finally {
        if ($doc) { try { if ($One -eq 'Excel') { $doc.Close($false) } elseif ($One -eq 'Word') { $doc.Close(0) } else { $doc.Close() } } catch {} }
        if ($app) { try { $app.Quit() } catch {} }
        Release $doc; Release $app
    }
    $r | ConvertTo-Json -Compress
    exit 0
}

# --- THE PARENT --------------------------------------------------------------------------------------------------------
$Apps = @($Apps | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
if (-not $Out -or $Apps.Count -eq 0 -or ($Apps | Where-Object { -not $progId.ContainsKey($_) })) {
    Write-Output 'usage: office-ready.ps1 -Out <folder> [-Apps Word,Excel,PowerPoint] [-Seconds 60] [-PlantHang]'
    exit 2
}
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$outFull = (Resolve-Path -LiteralPath $Out).Path
$shell = (Get-Process -Id $PID).Path
$records = @()
$notReady = 0
foreach ($appName in $Apps) {
    $name = $processName[$appName]
    $before = Get-ProcessIds $name
    if ($before.Count -gt 0) {
        $record = [ordered]@{ app = $appName; ready = $false; state = 'skipped'; seconds = 0; ended = 0
                              error = "already open (process $($before -join ', ')); not touched -- close it and run again" }
        $records += $record; $notReady++
        Write-Output ("{0}: SKIPPED -- {1}" -f $appName, $record.error)
        continue
    }
    $folder = Join-Path $outFull $appName.ToLower()
    if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $stdout = [IO.Path]::GetTempFileName()
    $arguments = @('-NoProfile', '-NonInteractive', '-File', "`"$PSCommandPath`"", '-One', $appName, '-Folder', "`"$folder`"",
                   '-Seconds', $Seconds)
    if ($PlantHang) { $arguments += '-PlantHang' }
    $child = Start-Process -FilePath $shell -ArgumentList $arguments -RedirectStandardOutput $stdout -WindowStyle Hidden -PassThru
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $done = $child.WaitForExit($Seconds * 1000)
    $elapsed = [math]::Round($clock.Elapsed.TotalSeconds, 1)
    $answer = $null
    if (-not $done) {
        try { $child.Kill($true) } catch {}
    } else {
        $raw = Get-Content -LiteralPath $stdout -Raw
        try { $answer = $raw | ConvertFrom-Json } catch { $answer = $null }
    }
    Remove-Item -LiteralPath $stdout -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 1500
    $left = @(Get-ProcessIds $name | Where-Object { $before -notcontains $_ })
    foreach ($id in $left) { try { Stop-Process -Id $id -Force } catch {} }
    if (-not $done) {
        $state = 'hung'
        $record = [ordered]@{ app = $appName; ready = $false; state = $state; seconds = $elapsed; ended = $left.Count
                              error = "no answer in $Seconds s -- a first-run, licence or activation dialog nobody can see?" }
    } elseif (-not $answer) {
        $record = [ordered]@{ app = $appName; ready = $false; state = 'no answer'; seconds = $elapsed; ended = $left.Count
                              error = 'the probe printed nothing it could read' }
    } else {
        $record = [ordered]@{ app = $appName; ready = [bool]$answer.ready; state = $(if ($answer.ready) { 'ready' } else { 'refused' })
                              version = $answer.version; build = $answer.build; seconds = $elapsed; ended = $left.Count
                              error = $answer.error }
    }
    $records += $record
    if (-not $record.ready) { $notReady++ }
    $line = if ($record.ready) { "READY -- version $($record.version), build $($record.build)" } else { "$($record.state.ToUpper()) -- $($record.error)" }
    Write-Output ("{0}: {1} in {2} s{3}" -f $appName, $line, $elapsed, $(if ($left.Count) { "; $($left.Count) process(es) it started ended" } else { '' }))
}
$records | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $outFull 'office-ready.json') -Encoding utf8
Write-Output ("office-ready: {0} program(s); {1} ready; {2} not" -f $Apps.Count, ($Apps.Count - $notReady), $notReady)
exit $(if ($notReady) { 1 } else { 0 })
