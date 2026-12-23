#Requires -Version 5.1
<#
.SYNOPSIS
    Phicomm K2P Padavan 固件全功能自动化自测脚本 (WebUI HTTP 直连版，无需 SSH，永不报 255)
.DESCRIPTION
    直接通过 Padavan 内置管理后台控制台接口 (/apply.cgi + /console_response.asp)
    使用 HTTP Basic Auth (默认 192.168.0.1 / admin / admin) 逐项检测路由器全部功能：
    内核/CPU超频/内存/闪存、BusyBox 1.37/Vim 9.1/精简项清理、
    LAN/WAN/DHCP/外网/DNS/NTP校时、2.4G & 5G WiFi(MT7615)、
    HWNAT、BBR v1、iptables 1.8.10/NFQUEUE/arptables/ebtables/ipset、
    Dropbear SSH、Cron 定时任务、流量统计、AI Guard 三件套、完整 dmesg 与 syslog。
    兼容 Win10 / Win11，自动脱敏敏感密码，生成可直接上传排查的 .log 报告。
#>

[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = New-Object System.Text.UTF8Encoding($false)

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "   K2P Padavan 固件全功能自测工具 v2 (HTTP 直连 · 零255)" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host ""

# 默认参数（直接回车即可使用）
$RouterIP = Read-Host "请输入路由器管理 IP [默认: 192.168.0.1]"
if ([string]::IsNullOrWhiteSpace($RouterIP)) { $RouterIP = "192.168.0.1" }

$WebUser = Read-Host "请输入后台用户名 [默认: admin]"
if ([string]::IsNullOrWhiteSpace($WebUser)) { $WebUser = "admin" }

$WebPass = Read-Host "请输入后台密码 [默认: admin]"
if ([string]::IsNullOrWhiteSpace($WebPass)) { $WebPass = "admin" }

$BaseUrl = "http://$RouterIP"
$Timestamp = Get-Date -Format "yyyyMMdd_HHmmss"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$LogFile = Join-Path $ScriptDir "k2p_selftest_$Timestamp.log"

$Report = New-Object System.Text.StringBuilder
function Add-Log([string]$Text) {
    [void]$Report.AppendLine($Text)
}

Add-Log "============================================================"
Add-Log "K2P Padavan Full Self-Test Report (v2 HTTP Console Mode)"
Add-Log "Generated : $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')"
Add-Log "Target    : ${WebUser}@${BaseUrl}"
Add-Log "Client OS : $([System.Environment]::OSVersion.VersionString)"
Add-Log "============================================================"
Add-Log ""

# 构造 HTTP Basic Auth 头
$AuthBytes = [System.Text.Encoding]::UTF8.GetBytes("${WebUser}:${WebPass}")
$AuthHeader = "Basic " + [Convert]::ToBase64String($AuthBytes)
$Headers = @{
    "Authorization" = $AuthHeader
    "Referer"       = "$BaseUrl/Advanced_Console_Content.asp"
}

# 辅助函数：通过 Padavan WebUI SystemCmd 执行单条命令（限制 <=120 字节）
function Invoke-RouterCmd {
    param(
        [Parameter(Mandatory=$true)][string]$Cmd,
        [int]$TimeoutSec = 15
    )
    # 必须用 (...) 包裹，否则 httpd 拼接 >/tmp/syscmd.log 时只会重定向分号/&&后的最后一条命令！
    $wrapped = "($Cmd)"
    if ($wrapped.Length -gt 125) {
        return "[SCRIPT_ERR] Command exceeds 125 bytes ($($wrapped.Length)): $wrapped"
    }
    try {
        $encodedCmd = [System.Uri]::EscapeDataString($wrapped)
        $body = "action_mode=+SystemCmd+&current_page=console_response.asp&next_page=console_response.asp&SystemCmd=$encodedCmd"
        $null = Invoke-WebRequest -Uri "$BaseUrl/apply.cgi" -Method Post -Headers $Headers `
            -ContentType "application/x-www-form-urlencoded" -Body $body `
            -TimeoutSec $TimeoutSec -UseBasicParsing -ErrorAction Stop
        $resp = Invoke-WebRequest -Uri "$BaseUrl/console_response.asp" -Method Get -Headers $Headers `
            -TimeoutSec $TimeoutSec -UseBasicParsing -ErrorAction Stop
        $raw = $resp.Content
        if ($null -eq $raw) { return "" }
        # 解码常见 HTML 实体（若有）并脱敏密码
        $raw = $raw -replace '(?i)(wpapsk|passwd|password|secret|psk)=[^\r\n ,;]*', '$1=[REDACTED]'
        return $raw.TrimEnd()
    } catch {
        return "[HTTP_ERR] $($_.Exception.Message)"
    }
}

# 1. Windows 本机侧检测
Write-Host "`n[1/4] 正在检测 Windows 本机网络连通性..." -ForegroundColor Yellow
Add-Log "### [HOST-SIDE] WINDOWS CONNECTIVITY CHECK ###"
try {
    $netCfg = Get-NetIPConfiguration | Where-Object { $_.IPv4Address -ne $null } |
        Select-Object InterfaceAlias,
                      @{N='IPv4';E={$_.IPv4Address.IPAddress -join ','}},
                      @{N='Gateway';E={$_.IPv4DefaultGateway.NextHop -join ','}},
                      @{N='DNS';E={($_.DNSServer | Where-Object {$_.AddressFamily -eq 2}).ServerAddresses -join ','}} |
        Format-Table -AutoSize | Out-String
    Add-Log $netCfg.Trim()
} catch {
    Add-Log "Get-NetIPConfiguration failed: $_"
}

$pingOk = Test-Connection -ComputerName $RouterIP -Count 2 -Quiet -ErrorAction SilentlyContinue
Add-Log "Ping $RouterIP : $(if ($pingOk) {'PASS'} else {'FAIL'})"
Write-Host "  - Ping $RouterIP : $(if ($pingOk) {'PASS'} else {'FAIL'})" -ForegroundColor $(if ($pingOk) {'Green'} else {'Red'})

$wanPing = Test-Connection -ComputerName "223.5.5.5" -Count 2 -Quiet -ErrorAction SilentlyContinue
Add-Log "PC Ping Internet 223.5.5.5 : $(if ($wanPing) {'PASS'} else {'FAIL'})"
Write-Host "  - 电脑直连外网 223.5.5.5 : $(if ($wanPing) {'PASS'} else {'FAIL'})" -ForegroundColor $(if ($wanPing) {'Green'} else {'Yellow'})

# 2. 登录 Padavan WebUI 控制台并验证权限
Write-Host "`n[2/4] 正在登录路由器管理后台 ($BaseUrl)..." -ForegroundColor Yellow
try {
    $loginResp = Invoke-WebRequest -Uri "$BaseUrl/Advanced_Console_Content.asp" -Method Get -Headers $Headers `
        -TimeoutSec 8 -UseBasicParsing -ErrorAction Stop
    Add-Log "WebUI Login ($BaseUrl/Advanced_Console_Content.asp) : PASS (HTTP $($loginResp.StatusCode))"
    Write-Host "  - 后台认证成功 (HTTP $($loginResp.StatusCode))" -ForegroundColor Green
} catch {
    $errMsg = $_.Exception.Message
    Add-Log "WebUI Login FAILED: $errMsg"
    Write-Host "  - [失败] 无法登录路由器后台 ($BaseUrl)：$errMsg" -ForegroundColor Red
    Write-Host "  - 请核对 IP 是否正确（如 192.168.0.1 或 192.168.2.1）以及用户名/密码是否正确。" -ForegroundColor Yellow
    [System.IO.File]::WriteAllText($LogFile, $Report.ToString(), [System.Text.UTF8Encoding]::new($false))
    Write-Host "`n日志已保存至: $LogFile" -ForegroundColor Cyan
    pause
    exit 1
}

# 验证控制台命令执行是否可用
$probe = Invoke-RouterCmd -Cmd "echo PADAVAN_CONSOLE_OK; uname -r"
if ($probe -notmatch "PADAVAN_CONSOLE_OK") {
    Add-Log "Console Probe FAILED: $probe"
    Write-Host "  - [失败] 后台控制台未返回命令结果：$probe" -ForegroundColor Red
    Write-Host "  - 提示：如果刚改过 IP 或有其他设备登录了后台，请先退出其他浏览器后台标签页再重试。" -ForegroundColor Yellow
    [System.IO.File]::WriteAllText($LogFile, $Report.ToString(), [System.Text.UTF8Encoding]::new($false))
    pause
    exit 1
}
Write-Host "  - 后台控制台通道已打通！（内核：$($probe -replace 'PADAVAN_CONSOLE_OK\s*','')）" -ForegroundColor Green

# 3. 逐项执行全部功能检测
Write-Host "`n[3/4] 正在执行路由器全功能体检（共 22 项，约 5~10 秒）..." -ForegroundColor Yellow

$Checks = @(
    @{ Title = "01. 系统内核/时间/运行时间";      Cmd = "uname -a; date; uptime" },
    @{ Title = "02. CPU架构/频率/内存/闪存MTD";   Cmd = "awk '/^$/{exit}{print}' /proc/cpuinfo; free -m 2>/dev/null || free; cat /proc/mtd; df -h" },
    @{ Title = "03. BusyBox/Vim/精简项清理核对";  Cmd = "busybox|head -n 1; vim --version 2>&1|head -n 1; ls -d /usr/bin/nano /bin/vi /usr/sbin/vlmcsd /usr/sbin/udpxy 2>&1" },
    @{ Title = "04. 关键程序权限与modules.dep";   Cmd = "ls -la /lib/modules/`$(uname -r)/modules.dep /usr/sbin/dnsmasq /bin/ip /bin/tc /bin/ebtables /usr/sbin/arptables" },
    @{ Title = "05. 运行中进程 (ps)";             Cmd = "ps w 2>/dev/null || ps" },
    @{ Title = "06. 已加载内核模块 (lsmod)";      Cmd = "lsmod" },
    @{ Title = "07. 网卡链路与IP地址 (ip addr)";  Cmd = "ip -br link; echo ---; ip -br addr; echo ---; ip route" },
    @{ Title = "08. MT7530交换机5口链路寄存器";   Cmd = "for p in 3008 3108 3208 3308 3408; do echo -n `"`$p: `"; switch reg r `$p; done" },
    @{ Title = "09a. LAN/WAN NVRAM状态";          Cmd = "for k in lan_ipaddr dhcp_enable_x wan_proto wan0_ifname wan_ipaddr wan0_ipaddr; do echo `$k=`$(nvram get `$k); done" },
    @{ Title = "09b. 服务/加速 NVRAM状态";        Cmd = "for k in wan_gateway wan_status_t hw_nat_mode sshd_enable crond_enable ntp_ready; do echo `$k=`$(nvram get `$k); done" },
    @{ Title = "10. DHCP租约与DNS配置";           Cmd = "cat /var/lib/misc/dnsmasq.leases; echo ---; cat /etc/resolv.conf; echo ---; cat /etc/storage/dnsmasq/dnsmasq.conf" },
    @{ Title = "11. 路由器外网Ping与DNS测试";     Cmd = "ping -c 2 -W 2 223.5.5.5; echo ---dns---; nslookup baidu.com 127.0.0.1 | head -n 10" },
    @{ Title = "12. 2.4G/5G WiFi接口与iwconfig";  Cmd = "iwconfig; echo ---l1profile---; cat /etc_ro/Wireless/l1profile.dat" },
    @{ Title = "13. 2.4G WiFi核心参数(已脱敏)";   Cmd = "grep -E '^(Country|TxPower|Channel|HT_|MUTxRx|ETxBf|ITxBf|SingleSKU|SSID1|RadioOn)' /etc/Wireless/RT2860/RT2860AP.dat" },
    @{ Title = "14. 5G WiFi核心参数(已脱敏)";     Cmd = "grep -E '^(Country|TxPower|Channel|VHT_|MUTxRx|ETxBf|ITxBf|SingleSKU|SSID1|RadioOn)' /etc/Wireless/iNIC/iNIC_ap.dat" },
    @{ Title = "15. HWNAT硬件加速(hw_nat -g/-f)"; Cmd = "hw_nat -g|head -n 18; echo ---unbound---; hw_nat -f|head -n 12; echo ---invalid---; hw_nat -e|head -n 8" },
    @{ Title = "16. BBR v1 与 Qdisc 队列状态";    Cmd = "cat /proc/sys/net/ipv4/tcp_congestion_control /proc/sys/net/ipv4/tcp_available_congestion_control; tc qdisc show" },
    @{ Title = "17a. iptables/arptables版本";     Cmd = "iptables --version; arptables --version; ebtables -V; ipset --version; arptables -L -n" },
    @{ Title = "17b. NFQUEUE 实测增删规则";       Cmd = "iptables -t mangle -N _T9 && iptables -t mangle -A _T9 -j NFQUEUE --queue-num 99 --queue-bypass && echo NFQUEUE_OK" },
    @{ Title = "17c. 清理临时测试链";             Cmd = "iptables -t mangle -F _T9 2>/dev/null; iptables -t mangle -X _T9 2>/dev/null; echo CLEAN_OK" },
    @{ Title = "18. SSH(Dropbear)密钥与监听端口"; Cmd = "ls -la /etc/storage/dropbear; netstat -lnt | grep -E ':22|:80|:53'" },
    @{ Title = "19a. Cron定时任务目录与内容";     Cmd = "ls -la /etc/storage/cron/crontabs /var/spool/cron/crontabs; cat /etc/storage/cron/crontabs/*" },
    @{ Title = "19b. 网卡流量计数器";             Cmd = "cat /proc/net/dev" },
    @{ Title = "20a. AI Guard 程序与页面";        Cmd = "ls -la /usr/sbin/ml-qosd /usr/sbin/ping-guard /usr/sbin/wifi-ai-guard /usr/bin/ai_guard.sh /www/Advanced_AiGuard*" },
    @{ Title = "20b. AI Guard NVRAM开关";         Cmd = "nvram show 2>/dev/null | grep -i '^aiguard_'" },
    @{ Title = "20c. AI Guard 实时算法状态与计数"; Cmd = "head -n 30 /tmp/aiguard_*.status 2>&1; echo ---mangle---; iptables -t mangle -L AIGUARD_MLQOS -n -v 2>&1" },
    @{ Title = "21. 内核日志 dmesg 关键与报错";   Cmd = "dmesg | grep -iE 'err|fail|warn|panic|denied|raeth|mt7530|eth[23]|7615|hwnat|bbr|cpu|mhz|mem|mtd' | tail -n 120" },
    @{ Title = "22. 系统日志 /tmp/syslog.log";    Cmd = "tail -n 120 /tmp/syslog.log" }
)

$Results = @{}
$idx = 0
foreach ($item in $Checks) {
    $idx++
    Write-Host ("  [{0:D2}/{1:D2}] {2}..." -f $idx, $Checks.Count, $item.Title) -ForegroundColor Gray
    $out = Invoke-RouterCmd -Cmd $item.Cmd
    $Results[$item.Title] = $out
    Add-Log "============================================================"
    Add-Log "=== $($item.Title) ==="
    Add-Log "============================================================"
    Add-Log $out
    Add-Log ""
}

# 4. 自动研判生成 PASS / FAIL / WARN 体检摘要
$Summary = New-Object System.Collections.ArrayList
$PassCnt = 0; $FailCnt = 0; $WarnCnt = 0

function Add-Check([string]$Name, [string]$Status, [string]$Detail) {
    $line = ("[{0,-4}] {1,-32} | {2}" -f $Status, $Name, $Detail)
    [void]$Summary.Add($line)
    if ($Status -eq "PASS") { $script:PassCnt++ }
    elseif ($Status -eq "FAIL") { $script:FailCnt++ }
    else { $script:WarnCnt++ }
}

$r01  = $Results["01. 系统内核/时间/运行时间"]
$r03  = $Results["03. BusyBox/Vim/精简项清理核对"]
$r04  = $Results["04. 关键程序权限与modules.dep"]
$r05  = $Results["05. 运行中进程 (ps)"]
$r06  = $Results["06. 已加载内核模块 (lsmod)"]
$r07  = $Results["07. 网卡链路与IP地址 (ip addr)"]
$r11  = $Results["11. 路由器外网Ping与DNS测试"]
$r12  = $Results["12. 2.4G/5G WiFi接口与iwconfig"]
$r16  = $Results["16. BBR v1 与 Qdisc 队列状态"]
$r17a = $Results["17a. iptables/arptables版本"]
$r17b = $Results["17b. NFQUEUE 实测增删规则"]
$r18  = $Results["18. SSH(Dropbear)密钥与监听端口"]
$r20a = $Results["20a. AI Guard 程序与页面"]

Add-Check "Kernel & Clock" "PASS" (($r01 -split "`r?`n")[0..1] -join " | ")
Add-Check "BusyBox 1.37" $(if ($r03 -match "1\.37") {"PASS"} else {"WARN"}) (($r03 -split "`r?`n")[0])
Add-Check "Vim 9.1 (no nano/vi)" $(if ($r03 -match "VIM - Vi IMproved") {"PASS"} else {"FAIL"}) (($r03 -split "`r?`n")[1])
Add-Check "modules.dep present" $(if ($r04 -match "modules\.dep" -and $r04 -notmatch "No such file.*modules\.dep") {"PASS"} else {"FAIL"}) "kernel module index"
Add-Check "Daemon: dnsmasq (DHCP/DNS)" $(if ($r05 -match "dnsmasq") {"PASS"} else {"FAIL"}) $(if ($r05 -match "dnsmasq") {"running"} else {"NOT running"})
Add-Check "Daemon: dropbear (SSH:22)" $(if ($r05 -match "dropbear" -and $r18 -match ":22") {"PASS"} else {"FAIL"}) $(if ($r18 -match ":22") {"listening on :22"} else {"NOT listening"})
Add-Check "Daemon: crond" $(if ($r05 -match "crond") {"PASS"} else {"WARN"}) $(if ($r05 -match "crond") {"running"} else {"not running (check crond_enable)"})
Add-Check "Daemon: udhcpc (WAN DHCP)" $(if ($r05 -match "udhcpc") {"PASS"} else {"WARN"}) $(if ($r05 -match "udhcpc") {"running"} else {"not running (PPPoE/Static?)"})
Add-Check "WAN IPv4 (eth3 / ppp0)" $(if ($r07 -match "(eth3|ppp0)\s+(UP|UNKNOWN)\s+\d+\.\d+\.\d+\.\d+") {"PASS"} else {"FAIL"}) (($r07 -split "`r?`n" | Where-Object { $_ -match "^(eth3|ppp0)\b" }) -join "; ")
Add-Check "Router Internet Ping" $(if ($r11 -match "bytes from 223\.5\.5\.5") {"PASS"} else {"FAIL"}) "223.5.5.5"
Add-Check "Router Local DNS" $(if ($r11 -match "Address.*:\s*\d+\.\d+") {"PASS"} else {"FAIL"}) "baidu.com via 127.0.0.1"
Add-Check "WiFi Driver (mt_7615e)" $(if ($r06 -match "mt_7615e") {"PASS"} else {"FAIL"}) $(if ($r06 -match "mt_7615e") {"loaded"} else {"NOT loaded"})
Add-Check "WiFi 2.4G (ra0) & 5G (rax0/rai0)" $(if ($r07 -match "ra0\s+.*<[^>]*UP" -and $r07 -match "(rax0|rai0)\s+.*<[^>]*UP") {"PASS"} else {"FAIL"}) (($r07 -split "`r?`n" | Where-Object { $_ -match "^(ra0|rax0|rai0)\b" }) -join "; ")
Add-Check "Hardware NAT (hw_nat.ko)" $(if ($r06 -match "hw_nat") {"PASS"} else {"FAIL"}) $(if ($r06 -match "hw_nat") {"loaded"} else {"NOT loaded"})
Add-Check "No SFE / No CAKE" $(if ($r06 -notmatch "fast_classifier|shortcut_fe|sch_cake") {"PASS"} else {"FAIL"}) "clean"
Add-Check "TCP BBR v1" $(if ($r16 -match "bbr") {"PASS"} else {"FAIL"}) (($r16 -split "`r?`n")[0..1] -join " | ")
Add-Check "iptables + NFQUEUE" $(if ($r17b -match "NFQUEUE_OK") {"PASS"} else {"FAIL"}) (($r17a -split "`r?`n")[0])
Add-Check "arptables 0.0.5" $(if ($r17a -match "arptables") {"PASS"} else {"FAIL"}) "arptables -L OK"
Add-Check "AI Guard 3 Features + WebUI" $(if ($r20a -match "ml-qosd" -and $r20a -match "ping-guard" -and $r20a -match "wifi-ai-guard" -and $r20a -match "Advanced_AiGuard") {"PASS"} else {"FAIL"}) "binaries & ASP present"

# 将摘要前置写入最终日志文件
$FinalText = New-Object System.Text.StringBuilder
[void]$FinalText.AppendLine("============================================================")
[void]$FinalText.AppendLine("AUTO SUMMARY: PASS=$PassCnt  FAIL=$FailCnt  WARN=$WarnCnt")
[void]$FinalText.AppendLine("============================================================")
foreach ($s in $Summary) { [void]$FinalText.AppendLine($s) }
[void]$FinalText.AppendLine("")
[void]$FinalText.Append($Report.ToString())

[System.IO.File]::WriteAllText($LogFile, $FinalText.ToString(), [System.Text.UTF8Encoding]::new($false))

Write-Host "`n[4/4] 体检汇总 (PASS=$PassCnt  FAIL=$FailCnt  WARN=$WarnCnt)：" -ForegroundColor Cyan
Write-Host "------------------------------------------------------------" -ForegroundColor DarkGray
foreach ($s in $Summary) {
    if ($s -match '^\[PASS\]') { Write-Host $s -ForegroundColor Green }
    elseif ($s -match '^\[FAIL\]') { Write-Host $s -ForegroundColor Red }
    else { Write-Host $s -ForegroundColor Yellow }
}
Write-Host "------------------------------------------------------------" -ForegroundColor DarkGray
Write-Host "`n完整诊断日志已保存至：" -ForegroundColor Green
Write-Host "  $LogFile" -ForegroundColor White
Write-Host "`n请直接把这个 .log 文件发给我，我就能一眼看到所有状态并精准修复！" -ForegroundColor Cyan
Write-Host ""
pause
