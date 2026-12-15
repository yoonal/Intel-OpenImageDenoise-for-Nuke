# Windows x64 EXE 安装器

0.1.1 是单个约 53 MB 的原生 Windows EXE；它在 Nuke 外安装，不需要 PowerShell、
系统 Python、额外打包的 Python 或管理员权限。共享 OIDN 2.5.1 运行库；已剔除
OIDN 测试程序、示例程序和 PDF，保留必要许可证。用户配置会备份，旧插件目录会
保留为 IntelOIDN.previous；不覆盖已有回滚备份。

[下载 EXE](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/releases/download/v0.1.1-preview/IntelOIDN-Setup-0.1.1-Win64.exe)

**当前 EXE 中实际包含 Nuke 15.1 和 17.0 DLL；不包含 17.1。** 17.1 SDK 尚未取得，
所测试的官方 17.1v1/v3 Windows 安装文件地址不可下载。不能把 17.0 DLL 当作 17.1
已验证兼容。节点在持有许可证的 Nuke 中实际渲染仍未验证。

## 版本兼容粒度

安装器按 Nuke 的 major.minor 自动选择 DLL。例如 17.1v1、17.1v2、17.1v3 通常共用
17.1 的一份 DLL，不必为每个 v 补丁版重新安装或编译；官方若特别说明 ABI 改变则需
另行处理。17.0 和 17.1 不假设二进制兼容，应使用对应系列 SDK 编译、验证。
新增每个系列只增加几十 KB 的 DLL，OIDN 模型与运行库只保留一份。

## 安装

1. 关闭 Nuke，运行 EXE。
2. 默认选择用户 .nuke 配置目录；自定义配置目录可 Browse 选择。
3. 点击 Install，成功后重启 Nuke。
4. 在已支持的 Nuke 中选择 ZL_Tools > CG > Intel OIDN Denoise。

## 旧脚本故障修复

0.1.0 旧 install.py 在 GUI 安装错误时调用 parser.exit，可能连同 Nuke 退出。
已修复为 GUI 中只显示错误、不退出宿主；原生 EXE 完全不调用 Nuke 来安装。
请勿继续在 Script Editor 运行下载的旧 0.1.0 安装脚本。

若启动 Nuke 就异常，可将用户 .nuke/IntelOIDN 目录临时改名为 IntelOIDN.disabled，
以停用插件；不要删除整个 .nuke 目录。

## 验证

[Windows EXE 测试](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47292270598)
通过：真实 EXE 首次安装、重复安装、旧目录迁移、用户 init.py 保留、已有备份冲突
保护，以及图形窗口启动。最终下载文件 SHA256 与内嵌 26 项文件校验一致。
