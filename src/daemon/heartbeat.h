#pragma once

#include <string>

namespace Heartbeat {

// 守护进程启动后在独立线程里调用：首次约 5 秒后执行一次，之后每 5 分钟一次。
// 行为与 scripts\pc_heartbeat.ps1 保持一致，但全部在 anytime_daemon.exe 内以隐藏子进程完成，
// 不再创建单独的 PowerShell 计划任务，避免周期性弹窗。
void StartLoop(std::wstring rootDir);

// 立即唤醒心跳线程执行一轮（配置变化或手动刷新设备时调用；可跨线程安全调用）
void Kick();

// 执行单轮心跳（供自检或调试使用）。返回是否完成了一轮（不代表每台设备都推送成功）。
bool RunOnce(const std::wstring& rootDir);

} // namespace Heartbeat
