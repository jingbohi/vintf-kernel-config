# VINTF Kernel Config (SYSVIPC + IPv6 NAT)

[![Release](https://img.shields.io/github/v/release/jingbohi/vintf-kernel-config)](https://github.com/jingbohi/vintf-kernel-config/releases)

纯 Zygisk 模块：在内存中重定向 `libvintf.so` 对框架兼容性矩阵的读取，将 `CONFIG_SYSVIPC` 与 `CONFIG_IP6_NF_NAT` 的内核要求由 `n` 改为 `y`。不再通过 magic mount 覆盖 `/system/etc/vintf/**`，因此不会在 `/proc/*/mountinfo` 中留下模块挂载点。

## 用途与关联项目

本模块为 [jingbohi/mi10s-droidspaces-kernel](https://github.com/jingbohi/mi10s-droidspaces-kernel)（Xiaomi Mi 10S / `thyme` 的 Droidspaces 内核构建项目）配套开发：

- 当该项目以 `enable_sysvipc_ipv6nat=1` 构建内核（打开 `SYSVIPC` 与 IPv6 NAT）时，需要安装本模块来消除 Android 13 开机 FCM 校验弹窗。
- 需配合 ReZygisk 等 Zygisk 实现使用；`v2.0` 起为纯 Zygisk 内存重定向，取代旧版 magic mount 方案。
- 同一套 Mi 10S 环境中使用的另一个配套模块是 [Treat Wheel Zygisk（修补版 fork）](https://github.com/jingbohi/Treat-Wheel-Zygisk)，用于 Zygisk 隐藏并修复了 zygote 重启后的 mountinfo 缓存崩溃。

## 功能

- 支持 `arm64-v8a` 与 `armeabi-v7a` 双架构。
- 通过 `zygisk::ModuleBase` 在 `postAppSpecialize` / `postServerSpecialize` 阶段安装 hook。
- 动态解析 `libvintf.so` 的 ELF relocation，定位 `android::base::ReadFileToString` 的 GOT 槽并替换为目标函数，不依赖硬编码地址。
- 仅对以下路径返回内嵌的修改后 XML：
  - `/system/etc/vintf/compatibility_matrix.3.xml`
  - `/system/etc/vintf/compatibility_matrix.4.xml`
  - `/system/etc/vintf/compatibility_matrix.5.xml`
  - `/system/etc/vintf/compatibility_matrix.6.xml`
  - `/system/etc/vintf/compatibility_matrix.7.xml`
- 其他路径继续调用原始 `ReadFileToString`。
- 正常运行时无日志输出，仅在 hook/解析失败时显示 `VintfZygisk` error 级别日志。

## 修改内容

内嵌的 compatibility_matrix.3..7.xml 与设备原始文件一致，仅调整：

- `CONFIG_SYSVIPC`：`n` → `y`
- `CONFIG_IP6_NF_NAT`（matrix 5/6/7）：`n` → `y`

## 安装

1. 从 [Releases](https://github.com/jingbohi/vintf-kernel-config/releases) 下载 `vintf-kernel-config-v2.0.zip`。
2. 在 Magisk / KernelSU / APatch 中作为模块安装并重启。
3. 确认 Zygisk 实现（如 ReZygisk）已启用，且模块 `zygisk/` 下的两个 `.so` 被加载。

升级自 v1.0-A1（magic mount 版本）时，`customize.sh` 会删除旧的 `$MODPATH/system` 挂载载荷，避免残留挂载。

## 构建

需要 Android NDK（默认路径 `/home/user/android-ndk-r31-beta1`，也可通过 `ANDROID_NDK_HOME` 指定）：

```bash
./build.sh
```

产物：

- `out/zygisk/arm64-v8a.so`
- `out/zygisk/armeabi-v7a.so`
- `out/vintf-kernel-config.zip`

当前 v2.0 产物校验：

```text
09a7152f787fe8f155a0f01076595303c5e1dce64da8ff20bafe25f52b2834fb  vintf-kernel-config-v2.0.zip
e52cea8f71b728f4c91cf967d868bd73d29427f39f9872a076d5ba56c2fb0a0c  zygisk/arm64-v8a.so
7788a37b79a227a059ce3f80805647c6fd961441799717ffdf47cb7943da355b  zygisk/armeabi-v7a.so
```

## 验证

- 全进程 `/proc/[0-9]*/mountinfo` 中 `vintf` 匹配数为 `0`。
- 64 位与 32 位探测进程均读取到修改后的矩阵：
  - `matrix.3..7 ok=1`
  - `SYSVIPC` 对应项全部为 `y`
  - matrix 5/6/7 的 `IP6_NF_NAT` 全部为 `y`
  - `pass_through_hosts ok=1 len=56`
- `VintfProbe verifyWithoutAvb=1`。
- `logcat` 中无 `VintfZygisk` 错误日志。

## 回滚

在管理器中禁用或卸载本模块并重启，即可恢复系统原始 `compatibility_matrix.*.xml` 读取行为。升级前的原模块备份可由设备 `/data/local/tmp/vintf-backup/` 恢复。

## 致谢

- `src/zygisk.hpp` 来自 [topjohnwu/zygisk-module-sample](https://github.com/topjohnwu/zygisk-module-sample)。
- 兼容性矩阵 XML 来自设备系统镜像。
