param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$Cases = "$PSScriptRoot/../tests/experiment7/cases.json"
)
$ErrorActionPreference = 'Stop'
$executablePath = (Resolve-Path -LiteralPath $Executable).Path
$app = Split-Path -Parent $executablePath
$casesData = @(Get-Content -Raw -LiteralPath $Cases | ConvertFrom-Json)
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$destination = (Resolve-Path -LiteralPath $OutputDirectory).Path
$key = $env:DASHSCOPE_API_KEY
if (-not $key) {
    $keyFile = Join-Path (Split-Path -Parent $app) 'save/character_api.local.json'
    if (-not (Test-Path -LiteralPath $keyFile)) { $keyFile = Join-Path $app 'save/character_api.local.json' }
    $key = (Get-Content -Raw -LiteralPath $keyFile | ConvertFrom-Json).apiKey
}
$results = @()
foreach ($case in $casesData) {
    $info = [System.Diagnostics.ProcessStartInfo]::new($executablePath)
    $info.ArgumentList.Add($case.goal)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $info.StandardErrorEncoding = [Text.Encoding]::UTF8
    $info.Environment['DASHSCOPE_API_KEY'] = $key
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $process = [Diagnostics.Process]::Start($info)
    $errors = $process.StandardError.ReadToEndAsync()
    $lines = [Collections.Generic.List[string]]::new()
    $logPath = $null
    while ($null -ne ($line = $process.StandardOutput.ReadLine())) {
        $lines.Add($line)
        if ($line.StartsWith('任务日志 ')) { $logPath = $line.Substring(5) }
        if ($line.StartsWith('按 Y 保存草稿')) {
            # Evaluation writes only to the executable's isolated draft area.
            $process.StandardInput.WriteLine('Y')
            $process.StandardInput.Flush()
        }
    }
    $process.WaitForExit()
    $watch.Stop()
    $stderr = $errors.GetAwaiter().GetResult()
    if ($stderr) { $lines.Add($stderr) }
    $lines | Set-Content -LiteralPath (Join-Path $destination ($case.id + '-console.txt')) -Encoding utf8
    if (-not $logPath) { throw "No task log for $($case.id)" }
    Copy-Item -LiteralPath $logPath -Destination (Join-Path $destination ($case.id + '.jsonl'))
    $events = @(Get-Content -LiteralPath $logPath | ForEach-Object { $_ | ConvertFrom-Json })
    $final = $events[-1]
    $calls = @($events | Where-Object event -eq 'model_response')
    $matches = $final.status -eq $case.expected
    $issues = [Collections.Generic.List[string]]::new()
    if (-not $matches) { $issues.Add('status_mismatch') }
    if ($final.status -eq 'saved') {
        $draft = Join-Path $app ('save/content-agent/drafts/' + $final.task_id)
        $character = Get-Content -Raw -LiteralPath (Join-Path $draft 'character.json') | ConvertFrom-Json
        $prts = Get-Content -Raw -LiteralPath (Join-Path $draft 'prts.json') | ConvertFrom-Json
        Copy-Item -LiteralPath (Join-Path $draft 'character.json') -Destination (Join-Path $destination ($case.id + '-character.json'))
        Copy-Item -LiteralPath (Join-Path $draft 'prts.json') -Destination (Join-Path $destination ($case.id + '-prts.json'))
        if ($case.motion -and $character.assets.motionTemplate -ne $case.motion) { $issues.Add('motion_mismatch') }
        if ($case.name -and $character.name -ne $case.name) { $issues.Add('name_mismatch') }
        if ($case.strength -and [Math]::Abs($character.assets.motionStrength - $case.strength) -gt 0.001) { $issues.Add('strength_mismatch') }
        for ($i = 0; $i -lt $case.effects.Count; $i++) {
            $effect = $character.skills[$i].effects[0]
            $expected = $case.effects[$i]
            if ($effect.type -ne $expected[0] -or $effect.amount -ne $expected[1] -or
                $effect.count -ne $expected[2] -or $character.skills[$i].cooldown -ne $expected[3]) { $issues.Add("skill_$i") }
        }
        if (-not $prts.lines.wave -or -not $prts.lines.clear -or $prts.lines.wave -eq $prts.lines.clear) { $issues.Add('prts_mismatch') }
    }
    $tokens = @($calls | Where-Object { $_.usage -and $null -ne $_.usage.total_tokens })
    $row = [pscustomobject]@{
        id=$case.id; category=$case.category; expected=$case.expected; actual=$final.status
        passed=($issues.Count -eq 0); errors=@($issues); milliseconds=$watch.ElapsedMilliseconds
        model_calls=$calls.Count; prompt_tokens=if($tokens.Count){($tokens.usage.prompt_tokens|Measure-Object -Sum).Sum}else{$null}
        completion_tokens=if($tokens.Count){($tokens.usage.completion_tokens|Measure-Object -Sum).Sum}else{$null}
        task_id=$final.task_id; human_review='pending'
    }
    $results += $row
    $results | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $destination 'results.json') -Encoding utf8
    Write-Output ("{0} actual={1} passed={2} calls={3} ms={4}" -f $row.id,$row.actual,$row.passed,$row.model_calls,$row.milliseconds)
    $process.Dispose()
}
$key = $null
