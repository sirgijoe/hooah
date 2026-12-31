$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

# 1. Error mapping (BadUrl, Unreachable)
$eout = @(& .\hua.cmd run compiler\tests\http_win\http_err_test.hua 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($eout -contains "http_win errors ok")) {
    Write-Output "FAIL http_win: http_err_test failed (exit $LASTEXITCODE)"
    $eout | ForEach-Object { Write-Output $_ }
    exit 1
}

# 2. Local HttpListener for 200 text, 200 binary with NUL, 404, and POST Bytes body
$listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, 0)
$listener.Start()
$port = $listener.LocalEndpoint.Port
$base = "http://127.0.0.1:$port"

$srvJob = Start-Job -ScriptBlock {
    param($port)
    # Use a fresh TcpListener? Wait: we can't pass $listener across jobs, so start listener inside job and wait, or use Runspace!
}
$srvJob | Remove-Job -Force

# Use a background PowerShell runspace in the same process so the bound port is ready immediately
$ps = [PowerShell]::Create()
$ps.AddScript({
    param($listener)
    for ($reqNum = 0; $reqNum -lt 8; $reqNum++) {
        $client = $listener.AcceptTcpClient()
        $stream = $client.GetStream()
        $buf = New-Object byte[] 4096
        # one Read may bring the headers without the body: read on until Content-Length bytes are here
        $read = 0; $need = -1
        do {
            $got = $stream.Read($buf, $read, $buf.Length - $read)
            $read += $got
            $soFar = [System.Text.Encoding]::ASCII.GetString($buf, 0, $read)
            $at = $soFar.IndexOf("`r`n`r`n")
            if ($at -ge 0) {
                $need = $at + 4
                if ($soFar.Substring(0, $at) -match "(?im)^Content-Length:\s*(\d+)") { $need += [int]$Matches[1] }
            }
        } while ($got -gt 0 -and $read -lt $buf.Length -and ($need -lt 0 -or $read -lt $need))
        $reqText = [System.Text.Encoding]::ASCII.GetString($buf, 0, $read)
        $firstLine = ($reqText -split "`r`n")[0]
        $hdrEnd = $reqText.IndexOf("`r`n`r`n")
        $bodyBytes = [byte[]]@()
        if ($hdrEnd -ge 0 -and $read -gt ($hdrEnd + 4)) {
            $bodyLen = $read - ($hdrEnd + 4)
            $bodyBytes = New-Object byte[] $bodyLen
            [Array]::Copy($buf, $hdrEnd + 4, $bodyBytes, 0, $bodyLen)
        }
        if ($firstLine -like "GET /text *") {
            $respBody = [System.Text.Encoding]::UTF8.GetBytes("hello win")
            $hdr = "HTTP/1.1 200 OK`r`nContent-Length: $($respBody.Length)`r`nConnection: close`r`n`r`n"
        } elseif ($firstLine -like "GET /bin *") {
            $respBody = [byte[]]@(65, 0, 66, 67)
            $hdr = "HTTP/1.1 200 OK`r`nContent-Length: $($respBody.Length)`r`nConnection: close`r`n`r`n"
        } elseif ($firstLine -like "GET /404 *") {
            $respBody = [System.Text.Encoding]::UTF8.GetBytes("nope")
            $hdr = "HTTP/1.1 404 Not Found`r`nContent-Length: $($respBody.Length)`r`nConnection: close`r`n`r`n"
        } elseif ($firstLine -like "POST /echo *") {
            $respBody = $bodyBytes
            $hdr = "HTTP/1.1 200 OK`r`nContent-Length: $($respBody.Length)`r`nConnection: close`r`n`r`n"
        } elseif ($firstLine -like "GET /who *") {
            $who = "none"
            foreach ($line in ($reqText -split "`r`n")) { if ($line -like "Authorization:*") { $who = $line.Substring(14).Trim() } }
            $respBody = [System.Text.Encoding]::ASCII.GetBytes($who)
            $hdr = "HTTP/1.1 200 OK`r`nContent-Length: $($respBody.Length)`r`nConnection: close`r`n`r`n"
        } elseif ($firstLine -like "GET /redir_who *") {
            $respBody = [byte[]]@()
            $hdr = "HTTP/1.1 302 Found`r`nLocation: who`r`nContent-Length: 0`r`nConnection: close`r`n`r`n"
        } elseif ($firstLine -like "GET /gz *") {
            $ms = New-Object System.IO.MemoryStream
            $gz = New-Object System.IO.Compression.GZipStream($ms, [System.IO.Compression.CompressionMode]::Compress, $true)
            $plain = [System.Text.Encoding]::ASCII.GetBytes("zipped hello")
            $gz.Write($plain, 0, $plain.Length)
            $gz.Close()
            $respBody = $ms.ToArray()
            $asked = if ($reqText -match "(?im)^Accept-Encoding:.*gzip") { "yes" } else { "no" }
            $hdr = "HTTP/1.1 200 OK`r`nContent-Encoding: gzip`r`nX-Asked: $asked`r`nContent-Length: $($respBody.Length)`r`nConnection: close`r`n`r`n"
        } else {
            $respBody = [byte[]]@()
            $hdr = "HTTP/1.1 400 Bad Request`r`nContent-Length: 0`r`nConnection: close`r`n`r`n"
        }
        $hdrBytes = [System.Text.Encoding]::ASCII.GetBytes($hdr)
        $stream.Write($hdrBytes, 0, $hdrBytes.Length)
        if ($respBody.Length -gt 0) { $stream.Write($respBody, 0, $respBody.Length) }
        $stream.Flush()
        $client.Close()
    }
}).AddArgument($listener) | Out-Null
$handle = $ps.BeginInvoke()

try {
    $bout = @(& .\hua.cmd run compiler\tests\http_win\http_body_test.hua -- $base 2>&1 | ForEach-Object { "$_" })
    $rc = $LASTEXITCODE
} finally {
    # stopping the listener first ends a server that is still waiting for a request the program never made
    Start-Sleep -Milliseconds 200
    $listener.Stop()
    try { $ps.EndInvoke($handle) | Out-Null } catch { }
    $ps.Dispose()
}

if ($rc -ne 0 -or -not ($bout -contains "http_win body ok")) {
    Write-Output "FAIL http_win: http_body_test failed (exit $rc)"
    $bout | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS http_win"
exit 0
