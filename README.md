# 红米 AC2100 (RM2100) · Padavan Linux 4.4.198 深度定制开源固件

[![Build Firmware](https://github.com/sharkcpt/padavan-rm2100-4.4/actions/workflows/build.yml/badge.svg)](https://github.com/sharkcpt/padavan-rm2100-4.4/actions/workflows/build.yml)
[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-blue.svg)](LICENSE)

面向 **红米 AC2100 (RM2100)** 的深度维护与性能优化版 Padavan 开源固件（**Linux 4.4.198** 内核），已实机验证有线/无线、硬件 NAT、BBR v1、IPv6、AI Guard 三大智能网络引擎、AP 模式兼容以及 MT7621 软重启稳定性。

---

## 硬件与固件信息

| 项目 | 规格 / 状态 |
| :--- | :--- |
| **适配机型** | 红米 AC2100 (RM2100)（MT7621A 双核四线程，默认稳定超频 **1100 MHz**） |
| **内核版本** | Linux **4.4.198** SMP |
| **闪存布局** | 128 MB 原生 NAND Flash（128 KB 对齐 `Kernel Size = 0x001E0000`） |
| **内存支持** | 128 MB DDR3 支持 512MB DDR3|
| **无线架构** | 双芯片：MT7603E 2.4G 2T2R (`ra0`) + MT7615N 5G 4T4R 非 DBDC (`rai0`，支持 160 MHz / 1733 Mbps + MU-MIMO + 波束成形 + US 全功率增强---->(仅为测试-请根据当地法规合理使用)) |
| **预编译固件** | [`RM2100_4.4.198.9-100.trx`](https://github.com/sharkcpt/padavan-rm2100-4.4/releases)（8.80 MB） |
| **SHA-256** | `d363ef38e72fde006d3e7ed611f7a24714429e155da5edb4d8f3207619447f51` |

---

## 核心特性与深度修复

### 1. 无线信号与速率深度优化
- 集成 **MT7615 信号功率增强修复**（`PowerUpenable=1`，地区码默认 `US`---->(仅为测试-请根据当地法规合理使用)，默认最大发射功率 `100%`）。
- 源码级默认开启 **MU-MIMO** 与 **波束成形（ETxBf / ITxBf）**，并合入防断连（信标超时 12 s → 60 s）与快速重连补丁。
- 红米 AC2100 5G 完整开启 **4T4R 160 MHz**（手机 2x2 实测协商 **1733 Mbps**），并配合 `wifi-ai-guard` 自动锁定 36–48 信道避免跌落 80 MHz。

### 2. 硬件加速与网络协议栈升级
- **硬件 NAT（`hw_nat.ko`）**：绑定阈值设为 `1`（极速接管连接、显著降低 CPU 占用），支持 IPv4 + IPv6 (`IPv6_5T`) 硬件转发，修复原厂 `hw_nat -e/-f/-g` IP/端口打印错位 Bug；彻底移除 SFE 软加速与 CAKE 队列算法。
- **拥塞控制**：内置并默认启用 **TCP BBR v1**。
- **完整 IPv6 支持**：将 Padavan `dhcp6c` 完整移植至 **BusyBox 1.37.0**（含 `ping6` / `traceroute6` / `FEATURE_IPV6`），同步升级 **dnsmasq 2.90**（IPv6 + IPset）。
- **防火墙与队列扩展**：升级 **iptables / ip6tables 1.8.10**、`libmnl 1.0.5`、`libnfnetlink 1.0.2`、`libnetfilter_queue 1.0.5`、`xt_NFQUEUE` / `nfnetlink_queue`，新增 **arptables 0.0.5**。

### 3. 自研 AI Guard 三大智能守护引擎（带 WebUI 独立开关与说明）
在后台 **高级设置 → 扩展功能 / AI 智能加速** 可一键启停与调参：
1. **`ml-qosd v2`（JA3 指纹 + 滑动窗口动态重分类）**：基于 `NFQUEUE` 识别加密代理、游戏、交互、视频与大流量下载，动态防误判；自动实时跟踪 `br0` 真实 LAN IP。
2. **`ping-guard`（卡尔曼滤波 + CUSUM 延迟闭环护航）**：基于国内 DNS（`223.5.5.5` / `119.29.29.29` / `223.6.6.6`）实时监测延迟抖动，平时满速、跳 Ping 瞬间压制后台下载。
3. **`wifi-ai-guard v2`（频谱重叠矩阵 + 上下文汤普森采样）**：原生 `SIOCGIWFREQ` 自动识别 2.4G/5G 接口，按早/午/晚高峰/深夜 4 时段动态选净信道；检测到 160 MHz (`VHT_BW=2`) 时自动锁定 36–48 信道。
- **AP 模式（`sw_mode=3`）安全适配**：自动跳过 WAN 限速/IFB/mangle，仅保留 `wifi-ai-guard` 与 `hw_nat` L2 桥接硬件卸载。

### 4. MT7621 软重启死机彻底修复（内核 + 用户态）
- 修复 `arch/mips/ralink/reset.c`：先 `smp_send_stop()` 停核，按芯片版本极性（E2 高有效 / E3+ 低有效）复位全部 PCIe0/1/2 及 FE/ETH DMA，回退超频 PLL 至原厂启动值，拉起 **10 ms MT7621 硬件看门狗强复位兜底**并清除 `SYSC_REG_RESET_CTRL` 锁存。
- 修复 `user/rc/rc.c`：软重启关闭 WAN/WiFi/LAN 前无条件卸载 `hw_nat.ko`，并补齐 BusyBox `sort -z` 修复 `mtd_storage.sh save` 配置落盘。

### 5. 核心组件全面升级与精简
- **BusyBox 1.37.0**（已含 CVE 修复 + `dhcp6c` + `sort -z`，彻底移除 `vi`）
- **Vim 9.1**（移除 `nano` 与 `vi`）
- **Dropbear 2024.86**（默认开启 SSH，免密/密码登录均正常）
- **OpenSSL 1.1.1w**、**cURL 8.11.1**、**dnsmasq 2.90**
- 精简去除 `vlmcsd`、`lanauth`、`lld2d`、`poptop`/`xl2tpd`、`igmpproxy`/`udpxy`、无用 `nls_*` 字符集等冗余组件；优化 16:9 / 1920×1080 WebUI 宽屏显示，修复定时任务与流量统计显示。

---

## 刷机与快速自测

- **刷机说明**：通过 Breed（选择小米/红米 AC2100 布局，固件偏移 `0x600000`）或 Padavan 后台直接刷入 `RM2100_4.4.198.9-100.trx`。
- **默认后台**：`http://192.168.2.1`（或刷入后沿用你原有 NVRAM 地址如 `192.168.0.1`），默认账号/密码 `admin` / `admin`。
- **Windows 一键全面自测**：下载仓库内 `tools/k2p_selftest.ps1` 与 `tools/运行全面自测.bat`，双击即可自动检测内核、Wi-Fi、HWNAT、BBR、IPv6、AI Guard 与防火墙状态并输出诊断日志。

---

## 本地与云端编译

### 方式一：GitHub Actions 一键云编译
Fork 本仓库后，进入 **Actions → Build RM2100 (4.4.198) Firmware → Run workflow**，约 15 分钟即可在 Artifacts 下载最新 `RM2100_4.4.198.9-100.trx`；推送 `v*` 标签还会自动发布 GitHub Release。

### 方式二：Ubuntu 22.04 / Debian 本地编译
```bash
sudo dpkg --add-architecture i386
sudo apt-get update
sudo apt-get install -y unzip libtool-bin curl wget cmake gperf gawk flex bison xxd fakeroot \
  kmod cpio git python3 python3-docutils gettext automake autopoint libgmp3-dev libmpc-dev \
  libmpfr-dev bsdmainutils autoconf pkg-config libglib2.0-dev libkmod-dev libz-dev libltdl-dev \
  zlib1g-dev libssl-dev libelf-dev bc rsync libncurses5-dev libc6:i386 libstdc++6:i386 zlib1g:i386

git clone https://github.com/sharkcpt/padavan-rm2100-4.4.git /opt/rt-n56u
cd /opt/rt-n56u/toolchain-mipsel && sh dl_toolchain.sh
cd /opt/rt-n56u/trunk
fakeroot ./build_firmware RM2100
# 编译产物位于 /opt/rt-n56u/trunk/images/RM2100_4.4.198.9-100.trx
```

---

## 开源协议与致谢
本项目基于 [Padavan (rt-n56u)](https://bitbucket.org/padavan/rt-n56u)、[hanwckf/rt-n56u](https://github.com/hanwckf/rt-n56u)、[candy999/padavan-tw](https://github.com/candy999/padavan-tw) 及 [simonming8888/mt7615-powerup-fixed](https://github.com/simonming8888/mt7615-powerup-fixed) 维护优化，遵循 **GPL-2.0** 协议开源。
