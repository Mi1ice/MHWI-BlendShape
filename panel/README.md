# 游戏内装备形态键面板

这是用于公开 API 验证的可选测试工具，也是 `MHWI-BlendShape.dll` 的独立调用方，适用于 MHWI Steam Build 15539686、D3D12 与 Stracker’s Loader。

## 安装和预览

将 `MHWI-BlendShape-Panel.dll` 与装备运行时安装在 `nativePC/plugins/`，并按[运行时说明](../README.md)安装配套的形态键文件。游戏获得焦点后按 **Del** 打开面板，选择部位和 LOD 0 子网格。下拉列表显示每个子网格的键数。

面板只提供手动预览。每行显示导出键名和 Runtime 读回的共享请求权重。拖动滑块立即调节，精确输入框按回车提交，范围为 0 到 1。**Del** 或 **×** 关闭面板，装备继续保持当前权重。编辑文字时 Del 用于删除。

当前面板未接入[自动表情执行适配层](../facial_expression/README.md#执行适配层)，不会检查自动控制状态。使用其他客户端调权时，请避免同时编辑同一个键。

覆盖该子网格的安装文件，点击 **重载当前子网格**。成功后列表采用新文件的顺序，同名键延续已有权重，新增键从零开始。失败时面板显示原因，仍可查看、调节上一次成功加载的版本，修复文件后可重试。

## 构建和回归

在 VS x64 开发者 PowerShell 中运行以下命令。`$deps` 是第三方依赖的父目录。在该目录中准备 Dear ImGui 的 `imgui-v1.93.0`（含 Win32、DX12 后端）和 SafetyHook 的 `safetyhook-local-v0.7.0`（含 SafetyHook、Zydis 合并源码及许可证）。

```powershell
./panel/build.ps1 -Dependencies $deps
```

默认输出到 `build/panel/`，包含 DLL 与第三方许可证。构建器会执行手动预览回归，核对跨调用方读回、调权和重新打开、改序重载保权、失败保留旧预览及过期选择提示。

## 许可证与署名

面板自有代码采用 [MIT 许可证](../LICENSES/MIT.txt)。

Copyright (c) 2026 Mi1ice

面板包附有 Dear ImGui、内置字体、stb、SafetyHook、Zydis 和 Zycore 的第三方声明。
