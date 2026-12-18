# REDMI Watch 5 eSIM (`o65m`) 魔改固件与 Canopus 原生生态

> 基于 [sensen1234/RedmiWatch5-ReserchNote](https://github.com/sensen1234/RedmiWatch5-ReserchNote) 持续扩展与工程化维护（Apache-2.0）。
>
> [!WARNING]
> **适用设备与风险提示**：本仓库仅针对 **REDMI Watch 5 eSIM（`miwear.watch.o65m`，固件 `3.110.078`）**，切勿刷入蓝牙版或其他型号。刷机前请核对 `SHA256SUMS.txt` 并确认了解回退方案；`*-dangerous.zip` 仅限作者自测，普通用户切勿刷入。

## 在线文档站（Cloudflare Pages，国内直连优化）

- **文档门户首页**：[`https://canopus-store-o65m.pages.dev/`](https://canopus-store-o65m.pages.dev/)
- **普通用户指南**：[`https://canopus-store-o65m.pages.dev/user/`](https://canopus-store-o65m.pages.dev/user/)（仓库源文档：[docs/USER_GUIDE.md](docs/USER_GUIDE.md)）
- **开发者文档**：[`https://canopus-store-o65m.pages.dev/dev/`](https://canopus-store-o65m.pages.dev/dev/)（仓库源文档：[docs/DEVELOPER_GUIDE.md](docs/DEVELOPER_GUIDE.md)）
- **Coding Agent 指南**：[`https://canopus-store-o65m.pages.dev/agent/`](https://canopus-store-o65m.pages.dev/agent/)（仓库源文档：[docs/CODING_AGENT_GUIDE.md](docs/CODING_AGENT_GUIDE.md)）
- **开发计划与进度**：[`https://canopus-store-o65m.pages.dev/roadmap/`](https://canopus-store-o65m.pages.dev/roadmap/)（仓库源文档：[docs/ROADMAP.md](docs/ROADMAP.md)）
- **提建议 / 报 Bug（免登录）**：[`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/)
- **Canopus Store 线上清单**：`https://canopus-store-o65m.pages.dev/manifest.json`

## 按角色选择阅读入口

| 你的身份 | 推荐入口 | 核心内容 |
| :--- | :--- | :--- |
| **普通用户 / 刷机玩家** | 👉 **[普通用户指南 (`docs/USER_GUIDE.md`)](docs/USER_GUIDE.md)** | 30 秒选固件、模块商店教程、录音高速导出（Termux 零依赖）、HRV 趋势看板、防变砖安全模式与紧急开关 |
| **固件 / 插件开发者** | 👉 **[开发者文档 (`docs/DEVELOPER_GUIDE.md`)](docs/DEVELOPER_GUIDE.md)** | `o65m` 硬件约束、AP/Sensor/ROMFS 补丁地址表、WAMR 调试桥、Canopus ABI 2 原生模块开发与逆向分析索引 |
| **AI / Coding Agent 协作者** | 👉 **[Coding Agent 指南 (`docs/CODING_AGENT_GUIDE.md`)](docs/CODING_AGENT_GUIDE.md)** | 10 秒投喂 Prompt、按任务路由的仓库上下文地图、`o65m` 硬件/NuttX 红线与本地验证门槛 |

## 核心特性速览（`v1.2.13`）

- **稳定精简与 GNSS 全套修复**：解除 20 应用/表盘上限（→ 256）与 350 MB 空间保留（→ 32 MB），修复快应用 `system.geolocation` 零值过滤、海拔刷新、EPO 辅助定位及 WAMR 多实例 eSIM 冲突。
- **Canopus 原生生态与模块商店**：内置 Canopus Supervisor 与零待机唤醒桥接器，支持表端一键安装 `video_player`、`cpu_freq`、`scrollbar`、`vglite_demo`、`rec_export` 及 HyperOS 4 风格原生健康模块（`sleep_h4` / `pressure_h4` / `breath_h4`）。
- **两级防变砖安全模式**：+30 秒错峰启动 + 单组件自愈 + 90 秒内连续 2 次异常重启自动熔断至纯净原厂状态。
- **一体化 CI/CD 分发**：每次 `v*` 发版自动构建全部固件变体、快应用 `.rpk`、原生 `.canopus` 模块，并将模块商店与双端文档站同步部署至 Cloudflare Pages。

## 常用直达链接

- [最新 Releases 下载](https://github.com/xxvinciaxx/RedmiWatch5-ReserchNote/releases/latest)
- [录音机高速导出保姆级教程](rec_export_server/README.md)
- [Canopus `o65m` 模块开发规范](docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md)
- [逆向分析与排障档案 (`analysis/`)](analysis/)