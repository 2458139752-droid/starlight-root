# Starlight Root 版

星流液态玻璃悬浮窗，Root 版 APK。包名 `com.starlight.root`，当前版本 v1.0。

## 功能

- 星流面板：高清星空背景（2240×1100）加实时光流，面板位置与原版一致
- 按钮、开关、键盘全部使用 AKUN LiquidGlass 原版玻璃组件代码
- 音量键按下切换悬浮窗显隐（不影响音量调节）
- 陀螺仪开关：关为静止可拖拽，开为倾斜视差
- 面板自录：录制开关把面板画面录成 30fps MP4，存到 Download 文件夹
- 字体为 Noto Sans CJK SC 子集，高分辨率图集不发糊
- APK 主页打开即后台预拉起，点启动立即出面板；停止按钮杀进程，状态自动同步

## 结构

- `native/` 原生面板源码（C++17、Dear ImGui、OpenGL ES 3）
- `assets/` 面板贴图与字体
- `apk/` APK 工程（主页 Activity 与打包脚本）
- `third_party/` 第三方组件

## 构建

需要 Android NDK r26d、JDK 17、Android SDK build-tools 35。

```bash
./build_root.sh   # 编译原生面板二进制
cd apk && ./build.sh   # 打包签名 APK（面板二进制放入 assets/starlight）
```

构建脚本里的工具链路径按本机环境修改。签名请使用自己的 keystore，仓库不含任何签名文件。

澎湃 OS 上原生二进制需多链系统 `libcrypto.so` 才能启动（libhwui 符号问题），构建脚本已处理。

## 说明

本项目基于开源组件二次开发：液态玻璃按钮基于 AKUN LiquidGlass 组件库（MIT，声明文件随源码保留），界面绘制使用 Dear ImGui，字体 Noto Sans CJK SC（SIL OFL 1.1，见 `assets/OFL-NotoSansCJK.txt`）。原作者署名与许可证声明均保留，本项目不宣称全原创。

需要 Root（KernelSU / Magisk）运行，arm64 设备，Android 8.0+。
