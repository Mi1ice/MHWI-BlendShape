# FaceHairToggle

游戏窗口处于前台时，按住 Ctrl 再点按 H，切换本地主角的基础脸、眼部反光层和发型。再次按键恢复当前装备决定的外观。每次启动游戏默认正常显示。

## 安装

适用于 Windows x64、Steam Build 15539686（游戏窗口版本 421810）及 Stracker’s Loader。将 `build/FaceHairToggle.dll` 放入游戏目录的 `nativePC/plugins/`，然后启动游戏。卸载时退出游戏并移除该 DLL。

## 模型范围

插件在游戏准备绘制模型时，核对当前本地主角的脸、发型和眼部附件槽。隐藏期间跳过这三个实例的绘制。头部装备遵循游戏原有显示规则。作者做进头盔、胸甲或其他装备的自定义脸和头发仍随所属装备显示。切换过程无需替换 MOD3 或修改存档。

## 构建

安装带 x64 C++ 工具链和 Windows SDK 的 Visual Studio Build Tools，运行本目录的 `build.cmd`。该插件可独立构建和使用。
