# REDMI Watch 5 eSIM (`o65m`) 强化固件与原生插件生态

> 基于 [sensen1234/RedmiWatch5-ReserchNote](https://github.com/sensen1234/RedmiWatch5-ReserchNote) 持续演进（Apache-2.0），当前主线版本 **`v1.4.21`**。
>
> [!WARNING]
> **仅限 REDMI Watch 5 eSIM（`miwear.watch.o65m`，固件 `3.110.078`）**，蓝牙版或其他型号切勿刷入。`*_lab.zip` 仅限作者自测，日常主力表请勿刷入。

## 在线文档与下载站（国内直连）

- **文档首页**：[`https://canopus-store-o65m.pages.dev/`](https://canopus-store-o65m.pages.dev/)
- **普通用户指南（推荐先看）**：[`https://canopus-store-o65m.pages.dev/user/`](https://canopus-store-o65m.pages.dev/user/)（源文件：[docs/USER_GUIDE.md](docs/USER_GUIDE.md)）
- **在线固件下载页（轻量增量包）**：[`https://canopus-store-o65m.pages.dev/releases/`](https://canopus-store-o65m.pages.dev/releases/)
- **开发计划与进度**：[`https://canopus-store-o65m.pages.dev/roadmap/`](https://canopus-store-o65m.pages.dev/roadmap/)
- **报 Bug / 提建议（免登录）**：[`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/)

## 核心亮点一览（`v1.4.21`）

- **解除限制 + GPS 彻底可用**：应用/表盘安装上限从 20 提升到 256，释放额外可用空间；彻底修复第三方快应用 GPS 搜不到星、海拔不刷新及 eSIM 异常掉线问题。
- **表端模块商店，一键装原生插件**：刷机后无需电脑，在手表打开「模块商店」即可在线安装和更新各类原生扩展。
- **全线统一为 3 款 HyperOS 4 杂交固件（内置 HRV + GNSS 完整修复）**：已退役纯 OS 3 及繁杂命名变体，收口为 `os4`（日常首选）、`os4_private`（极客升频+调试）与 `os4_lab`（作者高危实验）三款，全部内置全量 HyperOS 4 视听与原生 App 资源、低功耗 HRV 与完整 GNSS 修复，并提供 `< 25 MiB` 的 `*_code_slim.zip` 同档增量包（按发布清单核对资源基线，跨档请用全量包）；模块商店统一收口为四合一 **`o65m_core`**（旧版独立液态玻璃、动效引擎与 `vglite_demo` 已下架）。
- **手表看视频 & 录音高速导出**：内置硬件视频播放服务（支持本地 MP4、IPTV 与在线直播流畅播放）；录音机支持直连安卓手机 Termux 高速导出（提速 5–8 倍，支持断点续传）。
- **防变砖安全模式**：内置开机错峰启动与三连异常重启自动熔断，遇到插件冲突会自动退回纯净原厂系统开机，不会变砖。

## 按身份选择入口

| 你的需求 | 直达入口 |
| :--- | :--- |
| **我是普通表友，想选包、刷机、装插件** | 👉 **[普通用户指南 (`docs/USER_GUIDE.md`)](docs/USER_GUIDE.md)** |
| **我是开发者，想看固件地址、写模块或做二次开发** | 👉 **[开发者文档 (`docs/DEVELOPER_GUIDE.md`)](docs/DEVELOPER_GUIDE.md)** |
| **我用 AI / Coding Agent 协作开发** | 👉 **[Coding Agent 指南 (`docs/CODING_AGENT_GUIDE.md`)](docs/CODING_AGENT_GUIDE.md)** |

<details>
<summary>展开查看开发者与架构档案直达链接</summary>

- [最新 GitHub Releases 下载](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest)
- [录音机高速导出与手机视频中转教程](rec_export_server/README.md)
- [Canopus `o65m` 模块开发规范](docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md)
- [Canopus 全模块功耗、唤醒与收益比审计报告](analysis/CANOPUS-POWER-WAKEUP-AUDIT.md)
- [全部逆向分析与排障档案 (`analysis/`)](analysis/)

</details>
