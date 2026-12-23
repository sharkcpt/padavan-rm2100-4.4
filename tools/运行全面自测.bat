@echo off
chcp 65001 >nul
title K2P Padavan 全功能自动化自测工具
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0k2p_selftest.ps1"
