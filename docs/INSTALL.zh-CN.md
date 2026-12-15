# Windows 开发预览版安装

支持目标：Windows x64，Nuke 15.1、Nuke 17.0。每个 Nuke 版本使用独立安装包。

包内含真实编译的 IntelOIDNDenoise.dll、OIDN 2.5.1 运行库、许可证及安装脚本。
**不捆绑额外 Python，不要求安装系统 Python，也不需要用户编译。**

当前已通过真实 SDK 编译、核心测试及安装/重复安装检查；尚未在持有许可证的
Nuke 中验证节点加载与实际渲染，因此属于开发预览版。

## 安装

1. 下载与你 Nuke 主次版本匹配的 ZIP，并完整解压，不要直接在 ZIP 内运行。
2. 双击 `IntelOIDN/Install-Windows.cmd`。脚本查找对应 Nuke；自定义安装路径会弹出文件选择窗口。
3. 它用 Nuke 自带的 Python 运行安装，安装到用户 `.nuke/IntelOIDN/<版本>`。
4. 重启 Nuke，在 ZL_Tools > CG 菜单选择 **Intel OIDN Denoise**。

双击方式使用 Nuke 的终端模式，需要你的 Nuke 安装和许可证可用。若 PowerShell
策略或终端许可阻止运行，可在相应版本 Nuke 的 Script Editor 执行：

```python
import runpy
runpy.run_path(r"C:/实际解压目录/IntelOIDN/install.py", run_name="__main__")
```

把路径替换成实际路径。此方式使用当前 Nuke 自带 Python，安装前会检查 Nuke 版本。
安装脚本不会覆盖原有 init.py 内容，会增加带标记的加载代码，并保留原配置备份。
已有同版本同内容时重复安装不产生改动；升级保留 `.previous` 备份。

## 初次试用

- 建议先用一份测试工程验证，不直接替换旧工程的 Denoiser 节点。
- Beauty 输入使用线性、非预乘 RGB。需要时先 Unpremult，降噪后再 Premult。
- Albedo、Normal 可选；Normal 需要同时提供 Albedo，两者格式需与 Beauty 一致。
- 第一次选 CPU + Balanced。确认图像和 Alpha 后，再测试其他质量档位或 GPU。
- Show removed noise 是有正负值的原图减降噪结果，不受 Mix 影响。
- 本插件是空间降噪，不提供序列时域稳定处理。

## 卸载与回退

关闭 Nuke，删除 `.nuke/IntelOIDN/15.1` 或 `.nuke/IntelOIDN/17.0` 即停用对应版本。
加载代码在目录不存在时不会加载插件。彻底移除时，只删除 init.py 中标记的
IntelOIDN managed loader 段；不要覆盖其他新配置。升级后的 `.previous` 目录可用于回退。
