<!DOCTYPE html>
<html>
<head>
<title><#Web_Title#> - 智能护航 (AI Guard)</title>
<meta http-equiv="Content-Type" content="text/html; charset=utf-8">
<meta http-equiv="Pragma" content="no-cache">
<meta http-equiv="Expires" content="-1">

<link rel="shortcut icon" href="images/favicon.ico">
<link rel="icon" href="images/favicon.png">
<link rel="stylesheet" type="text/css" href="/bootstrap/css/bootstrap.min.css">
<link rel="stylesheet" type="text/css" href="/bootstrap/css/main.css">
<link rel="stylesheet" type="text/css" href="/bootstrap/css/engage.itoggle.css">

<script type="text/javascript" src="/jquery.js"></script>
<script type="text/javascript" src="/bootstrap/js/bootstrap.min.js"></script>
<script type="text/javascript" src="/bootstrap/js/engage.itoggle.min.js"></script>
<script type="text/javascript" src="/state.js"></script>
<script type="text/javascript" src="/general.js"></script>
<script type="text/javascript" src="/itoggle.js"></script>
<script type="text/javascript" src="/popup.js"></script>
<script>
var $j = jQuery.noConflict();

$j(document).ready(function() {
	init_itoggle('aiguard_mlqosd_enable');
	init_itoggle('aiguard_pingguard_enable');
	init_itoggle('aiguard_wifiai_enable');
});

function initial(){
	show_banner(1);
	show_menu(5, 8, 4);
	show_footer();
	load_body();
}

function applyRule(){
	if(validForm()){
		showLoading();
		document.form.action_mode.value = " Apply ";
		document.form.current_page.value = "/Advanced_AiGuard_Content.asp";
		document.form.next_page.value = "";
		document.form.submit();
	}
}

function validForm(){
	var dl = parseInt(document.form.aiguard_max_dl.value, 10);
	var ul = parseInt(document.form.aiguard_max_ul.value, 10);
	var sp = parseInt(document.form.aiguard_ping_spike.value, 10);
	var iv = parseInt(document.form.aiguard_wifi_interval.value, 10);
	if (isNaN(dl) || dl < 10 || dl > 1000) {
		alert("最大下行带宽范围应为 10 ~ 1000 Mbps！");
		document.form.aiguard_max_dl.focus();
		return false;
	}
	if (isNaN(ul) || ul < 5 || ul > 1000) {
		alert("最大上行带宽范围应为 5 ~ 1000 Mbps！");
		document.form.aiguard_max_ul.focus();
		return false;
	}
	if (isNaN(sp) || sp < 3 || sp > 150) {
		alert("跳 Ping 触发阈值范围应为 3 ~ 150 ms！");
		document.form.aiguard_ping_spike.focus();
		return false;
	}
	if (isNaN(iv) || iv < 120 || iv > 86400) {
		alert("Wi-Fi 智能巡检周期范围应为 120 ~ 86400 秒！");
		document.form.aiguard_wifi_interval.focus();
		return false;
	}
	return true;
}
</script>
</head>

<body onload="initial();" onunLoad="return unload_body();">

<div class="wrapper">
	<div class="container-fluid" style="padding-right: 0px">
		<div class="row-fluid">
			<div class="span3"><center><div id="logo"></div></center></div>
			<div class="span9">
				<div id="TopBanner"></div>
			</div>
		</div>
	</div>

	<div id="Loading" class="popup_bg"></div>

	<iframe name="hidden_frame" id="hidden_frame" src="" width="0" height="0" frameborder="0"></iframe>

	<form method="post" name="form" id="ruleForm" action="/start_apply.htm" target="hidden_frame">
	<input type="hidden" name="current_page" value="Advanced_AiGuard_Content.asp">
	<input type="hidden" name="next_page" value="">
	<input type="hidden" name="next_host" value="">
	<input type="hidden" name="sid_list" value="AiGuard;">
	<input type="hidden" name="group_id" value="">
	<input type="hidden" name="action_mode" value="">
	<input type="hidden" name="action_script" value="">

	<div class="container-fluid">
		<div class="row-fluid">
			<div class="span3">
				<!--Sidebar content-->
				<div class="well sidebar-nav side_nav" style="padding: 0px;">
					<ul id="mainMenu" class="clearfix"></ul>
					<ul class="clearfix">
						<li>
							<div id="subMenu" class="accordion"></div>
						</li>
					</ul>
				</div>
			</div>

			<div class="span9">
				<!--Body content-->
				<div class="row-fluid">
					<div class="span12">
						<div class="box well grad_colour_dark_blue">
							<h2 class="box_head round_top">自定义设置 - 智能护航 (AI Guard: ml-qosd v2 / ping-guard / wifi-ai-guard v2)</h2>
							<div class="round_bottom">
								<div class="row-fluid">
									<div id="tabMenu" class="submenuBlock"></div>
									<div class="alert alert-info" style="margin: 10px;">
										本页面内置三套面向 K2P (MT7621 + MT7615) 的轻量级 C 语言智能网络护航引擎：<b>ml-qosd v2</b>、<b>ping-guard</b> 与 <b>wifi-ai-guard v2</b>。三项功能均可独立开关，配合内核 <b>BBR v1</b>、<b>NFQUEUE</b> 及 <b>HTB + fq_codel</b>（已去除 CAKE）协同工作。
									</div>

									<!-- 模块 1: ml-qosd v2 -->
									<table width="100%" align="center" cellpadding="4" cellspacing="0" class="table">
										<tr>
											<th colspan="3" style="background-color: #E3E3E3;">1. JA3 指纹 + 滑动窗口动态重分类（升级 <code>ml-qosd v2</code>）</th>
										</tr>
										<tr>
											<th width="26%">启用 <code>ml-qosd v2</code></th>
											<td width="24%">
												<div class="main_itoggle">
													<div id="aiguard_mlqosd_enable_on_of">
														<input type="checkbox" id="aiguard_mlqosd_enable_fake" <% nvram_match_x("", "aiguard_mlqosd_enable", "1", "value=1 checked"); %><% nvram_match_x("", "aiguard_mlqosd_enable", "0", "value=0"); %>>
													</div>
												</div>
												<div style="position: absolute; margin-left: -10000px;">
													<input type="radio" value="1" name="aiguard_mlqosd_enable" id="aiguard_mlqosd_enable_1" <% nvram_match_x("", "aiguard_mlqosd_enable", "1", "checked"); %>><#checkbox_Yes#>
													<input type="radio" value="0" name="aiguard_mlqosd_enable" id="aiguard_mlqosd_enable_0" <% nvram_match_x("", "aiguard_mlqosd_enable", "0", "checked"); %>><#checkbox_No#>
												</div>
											</td>
											<td width="50%">
												<div class="aiguard-guide">
													<strong>使用说明：</strong>通过内核 <code>NFQUEUE</code>（队列 10，含 <code>--queue-bypass</code> 防断网保护）解析 TLS ClientHello 提取 <strong>JA3 指纹</strong>，结合 <strong>8×500ms 滑动窗口</strong> 实时监测单流包长分布与吞吐。可精准解决加密代理/长连接突然变身大文件下载或游戏流量时的误判问题，自动动态调整 <code>CONNMARK</code>（游戏 <code>0x10</code> &gt; 交互 <code>0x20</code> &gt; 视频 <code>0x30</code> &gt; 后台下载 <code>0x40</code>）。<br>
													<strong>建议：</strong>家中有游戏/视频会议且同时跑加密代理或下载时开启；纯跑分测速可关闭以走纯 HWNAT 硬件路径。
												</div>
											</td>
										</tr>
										<tr>
											<th>实时分类状态</th>
											<td colspan="2">
												<pre style="margin:0; padding:6px; font-size:12px; max-height:110px; overflow:auto;"><% nvram_dump("aiguard_mlqosd.status", ""); %></pre>
											</td>
										</tr>
									</table>

									<!-- 模块 2: ping-guard -->
									<table width="100%" align="center" cellpadding="4" cellspacing="0" class="table">
										<tr>
											<th colspan="3" style="background-color: #E3E3E3;">2. 卡尔曼滤波 + CUSUM 延迟闭环护航（新增 <code>ping-guard</code>）</th>
										</tr>
										<tr>
											<th width="26%">启用 <code>ping-guard</code></th>
											<td width="24%">
												<div class="main_itoggle">
													<div id="aiguard_pingguard_enable_on_of">
														<input type="checkbox" id="aiguard_pingguard_enable_fake" <% nvram_match_x("", "aiguard_pingguard_enable", "1", "value=1 checked"); %><% nvram_match_x("", "aiguard_pingguard_enable", "0", "value=0"); %>>
													</div>
												</div>
												<div style="position: absolute; margin-left: -10000px;">
													<input type="radio" value="1" name="aiguard_pingguard_enable" id="aiguard_pingguard_enable_1" <% nvram_match_x("", "aiguard_pingguard_enable", "1", "checked"); %>><#checkbox_Yes#>
													<input type="radio" value="0" name="aiguard_pingguard_enable" id="aiguard_pingguard_enable_0" <% nvram_match_x("", "aiguard_pingguard_enable", "0", "checked"); %>><#checkbox_No#>
												</div>
											</td>
											<td width="50%" rowspan="4">
												<div class="aiguard-guide">
													<strong>使用说明：</strong>内置无 fork 原生 ICMP 探测引擎，使用 <strong>1D 卡尔曼滤波器</strong> 持续估计干净的空载基准延迟，配合 <strong>CUSUM（累积和突变检测）</strong> 毫秒级捕捉拥塞跳 Ping 拐点。<br>
													• <strong>网络通畅时：</strong>不限制下载速度，后台下载可跑满最大宽带（例如 600Mbps / 约 70~75 MB/s）。<br>
													• <strong>堵车跳 Ping 时：</strong>瞬间乘法压制后台下载队列（<code>class 1:40</code>）上限，优先保游戏/语音低延迟；延迟平稳后自动平滑 AIMD 恢复满速。<br>
													<strong>参数填写：</strong>请将下方“最大下行/上行带宽”填为您宽带的实测满速值（Mbps）；“探测目标 IP”留空则默认轮询 <code>223.5.5.5 / 119.29.29.29 / 1.1.1.1</code>。
												</div>
											</td>
										</tr>
										<tr>
											<th>最大下行 / 上行带宽 (Mbps)</th>
											<td>
												下行 <input type="text" maxlength="4" class="input" style="width:52px;" name="aiguard_max_dl" value="<% nvram_get_x("", "aiguard_max_dl"); %>">
												&nbsp;上行 <input type="text" maxlength="4" class="input" style="width:52px;" name="aiguard_max_ul" value="<% nvram_get_x("", "aiguard_max_ul"); %>">
											</td>
										</tr>
										<tr>
											<th>跳 Ping 触发阈值 (ms)</th>
											<td>
												<input type="text" maxlength="3" class="input" style="width:60px;" name="aiguard_ping_spike" value="<% nvram_get_x("", "aiguard_ping_spike"); %>"> ms（推荐 10~15）
											</td>
										</tr>
										<tr>
											<th>自定义探测目标 IP（可选）</th>
											<td>
												<input type="text" maxlength="32" class="input" style="width:140px;" name="aiguard_ping_target" placeholder="留空自动多点轮询" value="<% nvram_get_x("", "aiguard_ping_target"); %>">
											</td>
										</tr>
										<tr>
											<th>实时延迟护航状态</th>
											<td colspan="2">
												<pre style="margin:0; padding:6px; font-size:12px; max-height:110px; overflow:auto;"><% nvram_dump("aiguard_pingguard.status", ""); %></pre>
											</td>
										</tr>
									</table>

									<!-- 模块 3: wifi-ai-guard v2 -->
									<table width="100%" align="center" cellpadding="4" cellspacing="0" class="table">
										<tr>
											<th colspan="3" style="background-color: #E3E3E3;">3. 频谱重叠矩阵 + 上下文汤普森采样（升级 <code>wifi-ai-guard v2</code>）</th>
										</tr>
										<tr>
											<th width="26%">启用 <code>wifi-ai-guard v2</code></th>
											<td width="24%">
												<div class="main_itoggle">
													<div id="aiguard_wifiai_enable_on_of">
														<input type="checkbox" id="aiguard_wifiai_enable_fake" <% nvram_match_x("", "aiguard_wifiai_enable", "1", "value=1 checked"); %><% nvram_match_x("", "aiguard_wifiai_enable", "0", "value=0"); %>>
													</div>
												</div>
												<div style="position: absolute; margin-left: -10000px;">
													<input type="radio" value="1" name="aiguard_wifiai_enable" id="aiguard_wifiai_enable_1" <% nvram_match_x("", "aiguard_wifiai_enable", "1", "checked"); %>><#checkbox_Yes#>
													<input type="radio" value="0" name="aiguard_wifiai_enable" id="aiguard_wifiai_enable_0" <% nvram_match_x("", "aiguard_wifiai_enable", "0", "checked"); %>><#checkbox_No#>
												</div>
											</td>
											<td width="50%" rowspan="2">
												<div class="aiguard-guide">
													<strong>使用说明：</strong>周期性调用 MT7615 驱动邻区扫描（<code>ra0</code> 2.4G / <code>rax0</code> 5G），计算 <strong>2.4G 相邻信道部分频谱重叠矩阵</strong> 与 <strong>5G 80MHz 绑定块干扰矩阵</strong>。<br>
													结合 <strong>4 时段上下文汤普森采样（早间 / 午间 / 晚高峰 18-23 点 / 深夜）</strong>，将各信道历史纯净度 Beta 分布持久化至 <code>/etc/storage/wifi_ai_priors.dat</code>，晚高峰直接选出最净信道（带 12% 迟滞防抖阈值，避免频繁切信道断流），无需反复试错！
												</div>
											</td>
										</tr>
										<tr>
											<th>智能扫描评估周期 (秒)</th>
											<td>
												<input type="text" maxlength="5" class="input" style="width:70px;" name="aiguard_wifi_interval" value="<% nvram_get_x("", "aiguard_wifi_interval"); %>"> 秒（推荐 1800 = 30 分钟）
											</td>
										</tr>
										<tr>
											<th>实时无线信道优化状态</th>
											<td colspan="2">
												<pre style="margin:0; padding:6px; font-size:12px; max-height:110px; overflow:auto;"><% nvram_dump("aiguard_wifiai.status", ""); %></pre>
											</td>
										</tr>
									</table>

									<table width="100%" align="center" cellpadding="4" cellspacing="0" class="table">
										<tr>
											<td style="border-top: 0 none; text-align: center;">
												<input type="button" class="btn btn-primary" style="width: 220px;" value="<#CTL_apply#>" onclick="applyRule();"/>
											</td>
										</tr>
									</table>
								</div>
							</div>
						</div>
					</div>
				</div>
			</div>
		</div>
	</div>

	</form>

	<div id="footer"></div>
</div>
</body>
</html>
