# Canopus Store (`com.canopus.store`)

轻量级独立手表快应用，用于在 REDMI Watch 5 eSIM (`o65m`) 上浏览、下载并 SHA-256 校验 `.canopus` 原生模块。

## 下载源架构

- **国内反代优先源**：`https://store-cf.luomu-theend.xyz/manifest.json` + `/modules/<filename>.canopus`
- **官方主源（Cloudflare Pages）**：`<pages_base>/manifest.json` + `/modules/<filename>.canopus`
  - 静态托管，免费额度无限流量与请求数，天然免疫存储 API 刷量计费风险。
  - `_headers` 为 `/modules/*` 设置 1 年 `immutable` CDN 缓存，`/manifest.json` 设置 5 分钟缓存。
- **备用源（GitHub Releases）**：`https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/latest/download/canopus_manifest.json`
  - 当 Cloudflare Pages 未配置或网络不可达时自动回退。

## 本地暂存协议

下载完成并通过纯 JS `SHA-256` 与字节数校验后，写入快应用私有目录（手表侧对应 `/data/quickapp/files/com.canopus.store/`）：

- `internal://files/stage/<id>.canopus`：校验通过的模块二进制
- `internal://files/install_cmd.txt`：安装请求行（`install <id> <version> <sha256> <filename>`）
- `internal://files/store_status.json`（可选只读）：手表侧回写已安装版本映射 `{"installed": {"cpu_freq": "1.3.0"}}`

## 本地开发与测试

```bash
cd canopus_store
npm test
npm install
npm run release
```
