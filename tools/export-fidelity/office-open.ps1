# tools/export-fidelity/office-open.ps1 -- guide cases A-92 and A-93 (`Stage8-SaveExport-Testing-Guide.md` §5.18), BY
# HAND on a machine with Excel and PowerPoint past their first run (`Stage8-SaveExport-Plan.md` §7, P-1; run
# `office-ready.ps1` first): every `.xlsx` opened by COM in the real Excel and every `.pptx` in the real PowerPoint,
# read-only, and what the program then holds READ BACK into JSON.
#
# WHAT IT JUDGES: that the program opens the file and ASKS NOTHING. Alerts are left ON, so a file the program would offer
# to repair stops it on a dialog nobody sees; EACH FILE IS OPENED IN A CHILD PROCESS OF ITS OWN, bounded at `-Seconds`
# (60, §3.2's rule 1), and one that does not answer in time is recorded `hung` -- a prompt, or a program that cannot
# finish -- and the program it started is ended. One that throws at open is recorded `not opened`, with its message. A
# program the person had open before is never touched: only processes that appeared during the file's own run are ended.
#
# WHAT IT READS BACK, for score.py and the guide (it grades nothing itself):
#   * EXCEL: each sheet's name; each cell of its used range that holds anything -- row, column, `Value2` and its type
#     (a number is a `double`, text a `string`), the `Text` Excel SHOWS, and `HasFormula`; and each merged area's
#     address. `=1+1` held as text reads back `HasFormula` false and shows `=1+1` (A-92).
#   * POWERPOINT: the slide's size; each shape's kind, left, top, width, height and rotation, its text and its type
#     size; and the presentation SAVED AS PDF by PowerPoint itself -- where PowerPoint draws each box's text, which a
#     reader of that PDF holds to the label (A-93).
#
#   pwsh -NoProfile -File tools/export-fidelity/office-open.ps1 -Out <folder> [-Seconds 60] <file.xlsx|file.pptx> ...
#
# Writes <folder>/<name>.<ext>.json for each file opened, <folder>/<name>.pptx.pdf for each presentation, and
# <folder>/office-open.json; prints a line per file and a summary; exit 0 when every file opened, 1 when one did not, 2
# on a usage error.

# No parameter takes a POSITION (word-open.ps1's lesson): the files are the remaining arguments; -One/-Json the child's.
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Out,
    [int]$Seconds = 60,
    [string]$One,
    [string]$Json,
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$Files
)

$ErrorActionPreference = 'Stop'

function Get-OfficeIds([string]$name) { @(Get-Process -Name $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Id }) }

function Invoke-Named($target, [string]$method, [string[]]$names, [object[]]$values) {
    # By NAMED arguments through IDispatch: PowerShell 7's COM binder refuses [Type]::Missing for the positions between.
    return $target.GetType().InvokeMember($method, [Reflection.BindingFlags]::InvokeMethod, $null, $target, $values, $null, $null, $names)
}

function Read-Excel([string]$path) {
    $read = [ordered]@{ sheets = @() }
    $excel = $null
    $book = $null
    try {
        $excel = New-Object -ComObject Excel.Application
        $excel.Visible = $false
        $excel.DisplayAlerts = $true          # a repair would ASK, and the parent's bound records it
        $excel.AutomationSecurity = 3         # msoAutomationSecurityForceDisable
        $book = Invoke-Named $excel.Workbooks 'Open' @('Filename', 'UpdateLinks', 'ReadOnly', 'AddToMru') @([object][string]$path, 0, $true, $false)
        foreach ($sheet in $book.Worksheets) {
            $cells = @()
            $merges = [Collections.Generic.List[string]]::new()
            $used = $sheet.UsedRange
            $rows = $used.Rows.Count
            $columns = $used.Columns.Count
            $top = $used.Row
            $left = $used.Column
            for ($r = 0; $r -lt $rows; $r++) {
                for ($c = 0; $c -lt $columns; $c++) {
                    $cell = $sheet.Cells.Item($top + $r, $left + $c)
                    $value = $cell.Value2
                    if ($cell.MergeCells) {
                        $area = $cell.MergeArea
                        if ($area.Row -eq $cell.Row -and $area.Column -eq $cell.Column) { $merges.Add($area.Address($false, $false)) }
                    }
                    if ($null -eq $value) { continue }
                    $cells += [ordered]@{ row = $top + $r; column = $left + $c; value = $value; type = $value.GetType().Name;
                                          text = [string]$cell.Text; formula = [bool]$cell.HasFormula }
                }
            }
            $read.sheets += [ordered]@{ name = $sheet.Name; cells = $cells; merges = @($merges) }
        }
    } finally {
        if ($book) { try { $book.Close($false) } catch {} }
        if ($excel) { try { $excel.Quit() } catch {} }
        if ($book) { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($book) }
        if ($excel) { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($excel) }
    }
    return $read
}

function Read-PowerPoint([string]$path, [string]$pdf) {
    $read = [ordered]@{ width = $null; height = $null; slides = @(); pdf = $null }
    $app = $null
    $deck = $null
    try {
        $app = New-Object -ComObject PowerPoint.Application
        $app.DisplayAlerts = 2                # ppAlertsAll: a repair would ASK, and the parent's bound records it
        $app.AutomationSecurity = 3
        # Open(FileName, ReadOnly, Untitled, WithWindow): read-only, no window.
        $deck = $app.Presentations.Open([string]$path, -1, 0, 0)
        $read.width = $deck.PageSetup.SlideWidth
        $read.height = $deck.PageSetup.SlideHeight
        foreach ($slide in $deck.Slides) {
            $shapes = @()
            foreach ($shape in $slide.Shapes) {
                $one = [ordered]@{ type = $shape.Type; left = $shape.Left; top = $shape.Top; width = $shape.Width; height = $shape.Height;
                                   rotation = $shape.Rotation; text = $null; size = $null }
                if ($shape.HasTextFrame -and $shape.TextFrame.HasText) {
                    $one.text = [string]$shape.TextFrame.TextRange.Text
                    $one.size = $shape.TextFrame.TextRange.Font.Size
                }
                $shapes += $one
            }
            $read.slides += , @($shapes)
        }
        $deck.SaveAs([string]$pdf, 32)       # ppSaveAsPDF: where PowerPoint itself draws every box's text
        $read.pdf = $pdf
    } finally {
        if ($deck) { try { $deck.Close() } catch {} }
        if ($app) { try { $app.Quit() } catch {} }
        if ($deck) { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($deck) }
        if ($app) { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($app) }
    }
    return $read
}

# --- THE CHILD: one file, one program ------------------------------------------------------------------------------------
if ($One) {
    if (-not $Json -or $Files) { Write-Output 'usage: -One <file> -Json <out.json>, and no other argument'; exit 2 }
    $result = [ordered]@{ file = $One; opened = $false; error = $null }
    try {
        $read = if ($One -like '*.xlsx') { Read-Excel $One } else { Read-PowerPoint $One ($Json -replace '\.json$', '.pdf') }
        $result.opened = $true
        $read | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $Json -Encoding utf8
    } catch {
        $result.error = $_.Exception.Message
    }
    $result | ConvertTo-Json -Compress
    exit 0
}

# --- THE PARENT ----------------------------------------------------------------------------------------------------------
if (-not $Out -or -not $Files -or $Files.Count -eq 0 -or $Seconds -lt 1) {
    Write-Output 'usage: office-open.ps1 -Out <folder> [-Seconds 60] <file.xlsx|file.pptx> ...'
    exit 2
}
foreach ($file in $Files) {
    if ($file -notlike '*.xlsx' -and $file -notlike '*.pptx') { Write-Output "usage: $file is neither .xlsx nor .pptx"; exit 2 }
}
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$folder = (Resolve-Path -LiteralPath $Out).Path
$shell = (Get-Process -Id $PID).Path
$records = @()
$failed = 0
foreach ($file in $Files) {
    $full = (Resolve-Path -LiteralPath $file).Path
    $program = if ($full -like '*.xlsx') { 'EXCEL' } else { 'POWERPNT' }
    $json = Join-Path $folder ((Split-Path -Leaf $full) + '.json')
    foreach ($old in @($json, ($json -replace '\.json$', '.pdf'))) { if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force } }
    $before = Get-OfficeIds $program
    $stdout = [IO.Path]::GetTempFileName()
    $child = Start-Process -FilePath $shell -ArgumentList @('-NoProfile', '-NonInteractive', '-File', "`"$PSCommandPath`"",
                                                           '-One', "`"$full`"", '-Json', "`"$json`"") `
                          -RedirectStandardOutput $stdout -WindowStyle Hidden -PassThru
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $done = $child.WaitForExit($Seconds * 1000)
    $taken = [math]::Round($clock.Elapsed.TotalSeconds, 1)
    if (-not $done) {
        try { $child.Kill($true) } catch {}
        $record = [ordered]@{ file = $full; opened = $false; error = "hung: no answer in $Seconds s (a prompt?)" }
    } else {
        $text = (Get-Content -LiteralPath $stdout -Raw)
        try { $record = $text | ConvertFrom-Json } catch { $record = [ordered]@{ file = $full; opened = $false; error = "no answer: $text" } }
    }
    Remove-Item -LiteralPath $stdout -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 500
    $left = @(Get-OfficeIds $program | Where-Object { $before -notcontains $_ })
    foreach ($id in $left) { try { Stop-Process -Id $id -Force } catch {} }
    $entry = [ordered]@{ file = $full; opened = [bool]$record.opened; read = $(if ($record.opened) { $json } else { $null });
                         error = $record.error; seconds = $taken; left = $left.Count }
    $records += $entry
    if (-not $entry.opened) { $failed++ }
    $state = if ($entry.opened) { 'opened' } else { "NOT OPENED -- $($entry.error)" }
    Write-Output ("{0}: {1} in {2} s{3}" -f (Split-Path -Leaf $full), $state, $taken,
                  $(if ($left.Count) { "; $($left.Count) $program left and ended" } else { '' }))
}
$records | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $folder 'office-open.json') -Encoding utf8
Write-Output ("office-open: {0} file(s); {1} opened; {2} not" -f $Files.Count, ($Files.Count - $failed), $failed)
exit $(if ($failed) { 1 } else { 0 })
