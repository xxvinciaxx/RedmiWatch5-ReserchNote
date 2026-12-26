#!/usr/bin/env python3
"""Zero-dependency static documentation & community site generator for Cloudflare Pages.

Reads docs/USER_GUIDE.md, docs/DEVELOPER_GUIDE.md, and docs/ROADMAP.md as the
single source of truth and renders a fast, self-contained Cloudflare Pages site:
  - <out_dir>/index.html         (Dual-audience landing portal)
  - <out_dir>/user/index.html    (End-user guide)
  - <out_dir>/dev/index.html     (Developer documentation)
  - <out_dir>/roadmap/index.html (Development roadmap & progress)
  - <out_dir>/feedback/index.html (No-login Bug / Feature feedback wall)
  - <out_dir>/_worker.js         (Cloudflare Pages Worker + D1 API for /api/feedback)
  - <out_dir>/assets/site.css
  - <out_dir>/assets/site.js

Safe to run directly into pages_dist/ alongside Canopus Store's manifest.json,
modules/, external_res/, and _headers without overwriting store files.
"""
from __future__ import annotations

import argparse
import html
import json
import re
from pathlib import Path

DEFAULT_GITHUB_REPO = "xxvinciaxx/o65m-hyperos4-hybrid"

SITE_CSS = """\
:root {
  --bg: #f8fafc;
  --surface: #ffffff;
  --surface-alt: #f1f5f9;
  --border: #e2e8f0;
  --text: #0f172a;
  --muted: #475569;
  --accent: #0ea5e9;
  --accent-soft: rgba(14, 165, 233, 0.12);
  --user-accent: #10b981;
  --dev-accent: #6366f1;
  --road-accent: #f59e0b;
  --fb-accent: #ec4899;
  --agent-accent: #14b8a6;
  --warn-bg: #fff7ed;
  --warn-border: #fb923c;
  --code-bg: #0f172a;
  --code-text: #e2e8f0;
  --radius: 14px;
}
[data-theme="dark"] {
  --bg: #0b1120;
  --surface: #111827;
  --surface-alt: #1e293b;
  --border: #1f2937;
  --text: #f1f5f9;
  --muted: #94a3b8;
  --accent: #38bdf8;
  --accent-soft: rgba(56, 189, 248, 0.14);
  --user-accent: #34d399;
  --dev-accent: #818cf8;
  --road-accent: #fbbf24;
  --fb-accent: #f472b6;
  --agent-accent: #2dd4bf;
  --warn-bg: rgba(251, 146, 60, 0.12);
  --warn-border: #f97316;
  --code-bg: #020617;
  --code-text: #e2e8f0;
}
* { box-sizing: border-box; }
html { scroll-behavior: smooth; }
body {
  margin: 0;
  font-family: -apple-system, BlinkMacSystemFont, "PingFang SC", "Hiragino Sans GB",
               "Microsoft YaHei", "Segoe UI", Roboto, sans-serif;
  background: var(--bg);
  color: var(--text);
  line-height: 1.7;
  -webkit-font-smoothing: antialiased;
}
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
.topbar {
  position: sticky; top: 0; z-index: 40;
  display: flex; align-items: center; justify-content: space-between; gap: 12px;
  padding: 12px 20px; flex-wrap: wrap;
  background: var(--surface);
  border-bottom: 1px solid var(--border);
}
.brand { font-weight: 700; font-size: 16px; color: var(--text); display: flex; align-items: center; gap: 8px; }
.badge {
  font-size: 12px; font-weight: 600; padding: 2px 8px; border-radius: 999px;
  background: var(--accent-soft); color: var(--accent);
}
.nav-links { display: flex; align-items: center; gap: 6px; flex-wrap: wrap; }
.nav-pill {
  padding: 6px 12px; border-radius: 999px; font-size: 14px; font-weight: 600;
  color: var(--muted); border: 1px solid transparent;
}
.nav-pill:hover { background: var(--surface-alt); text-decoration: none; color: var(--text); }
.nav-pill.active-user { background: rgba(16,185,129,0.14); color: var(--user-accent); border-color: rgba(16,185,129,0.3); }
.nav-pill.active-dev  { background: rgba(99,102,241,0.14); color: var(--dev-accent); border-color: rgba(99,102,241,0.3); }
.nav-pill.active-roadmap { background: rgba(245,158,11,0.14); color: var(--road-accent); border-color: rgba(245,158,11,0.3); }
.nav-pill.active-feedback { background: rgba(236,72,153,0.14); color: var(--fb-accent); border-color: rgba(236,72,153,0.3); }
.nav-pill.active-agent { background: rgba(20,184,166,0.14); color: var(--agent-accent); border-color: rgba(20,184,166,0.3); }
.nav-pill.active-releases { background: rgba(14,165,233,0.14); color: var(--accent); border-color: rgba(14,165,233,0.3); }
.rel-wrap { max-width: 980px; margin: 28px auto 48px; padding: 0 20px; display: flex; flex-direction: column; gap: 20px; }
.rel-card { background: var(--surface); border: 1px solid var(--border); border-radius: var(--radius); padding: 22px; }
.rel-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(260px, 1fr)); gap: 14px; margin-top: 14px; }
.rel-item { border: 1px solid var(--border); border-radius: 12px; padding: 14px; background: var(--surface-alt); display: flex; flex-direction: column; justify-content: space-between; gap: 10px; }
.rel-item h3 { margin: 0 0 4px; font-size: 15.5px; word-break: break-all; }
.rel-meta { font-size: 12.5px; color: var(--muted); }
.rel-actions { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; }
.rel-btn { display: inline-block; padding: 7px 12px; border-radius: 9px; font-size: 13px; font-weight: 600; background: var(--accent); color: #fff; }
.rel-btn:hover { opacity: 0.92; text-decoration: none; }
.rel-btn-sec { display: inline-block; padding: 6px 11px; border-radius: 9px; font-size: 12.5px; font-weight: 600; border: 1px solid var(--border); background: var(--surface); color: var(--text); }
.rel-btn-sec:hover { border-color: var(--accent); text-decoration: none; }
.rel-tag { display: inline-block; font-size: 11px; font-weight: 700; padding: 2px 7px; border-radius: 999px; background: var(--accent-soft); color: var(--accent); margin-right: 6px; }
.theme-btn {
  cursor: pointer; border: 1px solid var(--border); background: var(--surface-alt);
  color: var(--text); border-radius: 999px; padding: 6px 12px; font-size: 13px;
}
.hero {
  max-width: 1040px; margin: 36px auto 24px; padding: 0 20px; text-align: center;
}
.hero h1 { font-size: clamp(26px, 4vw, 38px); margin: 0 0 12px; line-height: 1.25; }
.hero p { color: var(--muted); font-size: 16px; max-width: 700px; margin: 0 auto 24px; }
.cards {
  max-width: 1040px; margin: 0 auto 28px; padding: 0 20px;
  display: grid; grid-template-columns: repeat(auto-fit, minmax(280px, 1fr)); gap: 18px;
}
.card {
  display: flex; flex-direction: column; justify-content: space-between;
  background: var(--surface); border: 1px solid var(--border); border-radius: var(--radius);
  padding: 24px; transition: transform 0.15s ease, border-color 0.15s ease;
  color: var(--text);
}
.card:hover { transform: translateY(-3px); text-decoration: none; }
.card.user:hover { border-color: var(--user-accent); }
.card.dev:hover  { border-color: var(--dev-accent); }
.card.road:hover { border-color: var(--road-accent); }
.card.fb:hover   { border-color: var(--fb-accent); }
.card-tag {
  display: inline-block; font-size: 12px; font-weight: 700; padding: 3px 10px;
  border-radius: 999px; margin-bottom: 10px; width: fit-content;
}
.card.user .card-tag { background: rgba(16,185,129,0.14); color: var(--user-accent); }
.card.dev  .card-tag { background: rgba(99,102,241,0.14); color: var(--dev-accent); }
.card.road .card-tag { background: rgba(245,158,11,0.14); color: var(--road-accent); }
.card.fb   .card-tag { background: rgba(236,72,153,0.14); color: var(--fb-accent); }
.card h2 { margin: 0 0 8px; font-size: 20px; }
.card p { margin: 0 0 14px; color: var(--muted); font-size: 14px; }
.card ul { margin: 0 0 18px; padding-left: 18px; color: var(--muted); font-size: 13.5px; }
.card li { margin: 4px 0; }
.card-cta { font-weight: 700; font-size: 14.5px; }
.card.user .card-cta { color: var(--user-accent); }
.card.dev  .card-cta { color: var(--dev-accent); }
.card.road .card-cta { color: var(--road-accent); }
.card.fb   .card-cta { color: var(--fb-accent); }
.quick-bar {
  max-width: 1040px; margin: 0 auto 48px; padding: 0 20px;
  display: flex; flex-wrap: wrap; gap: 10px; justify-content: center;
}
.quick-link {
  background: var(--surface); border: 1px solid var(--border); border-radius: 10px;
  padding: 9px 15px; font-size: 13.5px; color: var(--text); font-weight: 500;
}
.quick-link:hover { border-color: var(--accent); text-decoration: none; }
.layout {
  max-width: 1200px; margin: 0 auto; padding: 24px 20px 64px;
  display: grid; grid-template-columns: 250px minmax(0, 1fr); gap: 32px;
}
.sidebar {
  position: sticky; top: 72px; align-self: start;
  max-height: calc(100vh - 96px); overflow-y: auto;
  background: var(--surface); border: 1px solid var(--border);
  border-radius: var(--radius); padding: 16px;
}
.search-input, .field-input, .field-textarea, .field-select {
  width: 100%; padding: 9px 12px; border-radius: 10px;
  border: 1px solid var(--border); background: var(--bg); color: var(--text);
  font-size: 14px; font-family: inherit;
}
.search-input { font-size: 13px; margin-bottom: 12px; }
.toc-title { font-size: 12px; font-weight: 700; color: var(--muted); text-transform: uppercase; margin: 0 0 8px; }
.toc { list-style: none; padding: 0; margin: 0; font-size: 13.5px; }
.toc li { margin: 4px 0; }
.toc li.toc-h3 { padding-left: 12px; font-size: 13px; }
.toc a { color: var(--muted); display: block; padding: 3px 6px; border-radius: 6px; }
.toc a:hover { background: var(--surface-alt); color: var(--text); text-decoration: none; }
.doc {
  background: var(--surface); border: 1px solid var(--border);
  border-radius: var(--radius); padding: 32px 36px; min-width: 0;
}
.doc h1 { margin-top: 0; font-size: 28px; border-bottom: 1px solid var(--border); padding-bottom: 12px; }
.doc h2 { margin-top: 32px; font-size: 21px; padding-bottom: 6px; border-bottom: 1px solid var(--border); }
.doc h3 { margin-top: 22px; font-size: 17px; }
.doc blockquote {
  margin: 16px 0; padding: 12px 16px; border-left: 4px solid var(--warn-border);
  background: var(--warn-bg); border-radius: 0 10px 10px 0; color: var(--text);
}
.doc blockquote p { margin: 4px 0; }
.doc code {
  font-family: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
  font-size: 0.88em; background: var(--surface-alt); padding: 2px 6px; border-radius: 6px;
}
.code-wrap { position: relative; margin: 16px 0; }
.doc pre {
  margin: 0; padding: 16px; border-radius: 10px;
  background: var(--code-bg); color: var(--code-text);
  overflow-x: auto; font-size: 13.5px; line-height: 1.55;
}
.doc pre code { background: transparent; padding: 0; color: inherit; font-size: inherit; }
.copy-btn {
  position: absolute; top: 8px; right: 8px; cursor: pointer;
  background: rgba(255,255,255,0.12); color: #e2e8f0; border: 1px solid rgba(255,255,255,0.2);
  border-radius: 6px; padding: 4px 10px; font-size: 12px;
}
.copy-btn:hover { background: rgba(255,255,255,0.22); }
.table-wrap { overflow-x: auto; margin: 16px 0; border: 1px solid var(--border); border-radius: 10px; }
.doc table { width: 100%; border-collapse: collapse; font-size: 14px; }
.doc th, .doc td { padding: 10px 12px; border-bottom: 1px solid var(--border); text-align: left; }
.doc th { background: var(--surface-alt); font-weight: 600; white-space: nowrap; }
.doc tr:last-child td { border-bottom: none; }
.doc ul, .doc ol { padding-left: 22px; }
.doc li { margin: 5px 0; }
.hidden-hit { display: none !important; }
.fb-wrap { max-width: 960px; margin: 28px auto 64px; padding: 0 20px; }
.fb-panel {
  background: var(--surface); border: 1px solid var(--border);
  border-radius: var(--radius); padding: 24px; margin-bottom: 24px;
}
.fb-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 12px; margin-bottom: 12px; }
.fb-label { display: block; font-size: 13px; font-weight: 600; color: var(--muted); margin-bottom: 5px; }
.btn-primary {
  cursor: pointer; border: none; border-radius: 10px; padding: 10px 20px;
  font-size: 15px; font-weight: 700; background: var(--accent); color: #ffffff;
}
.btn-primary:disabled { opacity: 0.55; cursor: not-allowed; }
.fb-toolbar { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 10px; margin-bottom: 16px; }
.tab-group { display: flex; flex-wrap: wrap; gap: 6px; }
.tab-btn {
  cursor: pointer; border: 1px solid var(--border); background: var(--surface-alt);
  color: var(--muted); border-radius: 999px; padding: 5px 12px; font-size: 13px; font-weight: 600;
}
.tab-btn.active { background: var(--accent-soft); color: var(--accent); border-color: var(--accent); }
.fb-item {
  background: var(--surface); border: 1px solid var(--border); border-radius: var(--radius);
  padding: 18px 20px; margin-bottom: 12px; display: flex; gap: 16px; align-items: flex-start;
}
.vote-btn {
  cursor: pointer; min-width: 58px; padding: 8px 10px; border-radius: 10px;
  border: 1px solid var(--border); background: var(--surface-alt); color: var(--text);
  font-weight: 700; font-size: 13.5px; text-align: center;
}
.vote-btn.voted { border-color: var(--accent); background: var(--accent-soft); color: var(--accent); }
.fb-meta { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-bottom: 6px; font-size: 12.5px; color: var(--muted); }
.pill { padding: 2px 8px; border-radius: 999px; font-weight: 700; font-size: 11.5px; }
.pill-bug { background: rgba(239,68,68,0.14); color: #ef4444; }
.pill-feature { background: rgba(16,185,129,0.14); color: var(--user-accent); }
.pill-question { background: rgba(14,165,233,0.14); color: var(--accent); }
.pill-open { background: var(--surface-alt); color: var(--muted); }
.pill-in_progress { background: rgba(245,158,11,0.16); color: var(--road-accent); }
.pill-done { background: rgba(16,185,129,0.16); color: var(--user-accent); }
.pill-wontfix { background: rgba(148,163,184,0.2); color: var(--muted); }
.fb-reply {
  margin-top: 10px; padding: 10px 14px; border-radius: 10px;
  background: var(--accent-soft); border-left: 3px solid var(--accent); font-size: 13.5px;
}
.fb-msg { margin-top: 10px; font-size: 13.5px; font-weight: 600; }
.hp-field { position: absolute; left: -9999px; opacity: 0; pointer-events: none; }
footer {
  text-align: center; padding: 24px 20px; color: var(--muted); font-size: 13px;
  border-top: 1px solid var(--border);
}
@media (max-width: 860px) {
  .layout { grid-template-columns: 1fr; }
  .sidebar { position: static; max-height: none; }
  .doc { padding: 20px; }
  .fb-item { flex-direction: column; }
}
"""

SITE_JS = """\
(function () {
  var root = document.documentElement;
  var saved = localStorage.getItem("o65m-theme");
  if (saved) {
    root.setAttribute("data-theme", saved);
  } else if (window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches) {
    root.setAttribute("data-theme", "dark");
  }
  var btn = document.getElementById("theme-toggle");
  if (btn) {
    btn.addEventListener("click", function () {
      var next = root.getAttribute("data-theme") === "dark" ? "light" : "dark";
      root.setAttribute("data-theme", next);
      localStorage.setItem("o65m-theme", next);
    });
  }
  document.querySelectorAll(".copy-btn").forEach(function (b) {
    b.addEventListener("click", function () {
      var pre = b.parentElement.querySelector("pre");
      if (!pre || !navigator.clipboard) return;
      navigator.clipboard.writeText(pre.innerText).then(function () {
        var orig = b.textContent;
        b.textContent = "已复制";
        setTimeout(function () { b.textContent = orig; }, 1400);
      });
    });
  });
  var search = document.getElementById("doc-search");
  if (search) {
    search.addEventListener("input", function () {
      var q = search.value.trim().toLowerCase();
      document.querySelectorAll(".toc li").forEach(function (li) {
        var hit = !q || li.textContent.toLowerCase().indexOf(q) !== -1;
        li.classList.toggle("hidden-hit", !hit);
      });
    });
  }
})();
"""

WORKER_JS = """\
const SCHEMA_SQL = `
CREATE TABLE IF NOT EXISTS feedback_items (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  kind TEXT NOT NULL CHECK (kind IN ('bug', 'feature', 'question')),
  title TEXT NOT NULL,
  body TEXT NOT NULL,
  firmware TEXT NOT NULL DEFAULT '',
  nickname TEXT NOT NULL DEFAULT '匿名手表玩家',
  status TEXT NOT NULL DEFAULT 'open' CHECK (status IN ('open', 'in_progress', 'done', 'wontfix')),
  votes INTEGER NOT NULL DEFAULT 1,
  admin_reply TEXT NOT NULL DEFAULT '',
  client_hash TEXT NOT NULL DEFAULT '',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);`;

function jsonResp(data, status = 200) {
  return new Response(JSON.stringify(data), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": "no-store",
    },
  });
}

async function sha256Hex(text) {
  const buf = new TextEncoder().encode(text);
  const digest = await crypto.subtle.digest("SHA-256", buf);
  return Array.from(new Uint8Array(digest))
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("")
    .slice(0, 24);
}

async function ensureSchema(db) {
  await db.prepare(SCHEMA_SQL).run();
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (!url.pathname.startsWith("/api/feedback")) {
      return env.ASSETS.fetch(request);
    }

    const db = env.FEEDBACK_DB;
    if (!db) {
      return jsonResp(
        { error: "FEEDBACK_DB_NOT_BOUND", message: "尚未在 Cloudflare Pages 绑定 D1 数据库 FEEDBACK_DB" },
        503
      );
    }

    try {
      await ensureSchema(db);

      // GET /api/feedback?status=&kind=&sort=
      if (request.method === "GET" && url.pathname === "/api/feedback") {
        const status = url.searchParams.get("status") || "";
        const kind = url.searchParams.get("kind") || "";
        const sort = url.searchParams.get("sort") === "votes" ? "votes DESC, id DESC" : "id DESC";
        const where = [];
        const binds = [];
        if (["open", "in_progress", "done", "wontfix"].includes(status)) {
          where.push("status = ?");
          binds.push(status);
        }
        if (["bug", "feature", "question"].includes(kind)) {
          where.push("kind = ?");
          binds.push(kind);
        }
        const clause = where.length ? "WHERE " + where.join(" AND ") : "";
        const sql = `SELECT id, kind, title, body, firmware, nickname, status, votes, admin_reply, created_at
                     FROM feedback_items ${clause} ORDER BY ${sort} LIMIT 100`;
        const { results } = await db.prepare(sql).bind(...binds).all();
        return jsonResp({ items: results || [] });
      }

      // POST /api/feedback
      if (request.method === "POST" && url.pathname === "/api/feedback") {
        const payload = await request.json().catch(() => null);
        if (!payload || typeof payload !== "object") {
          return jsonResp({ error: "INVALID_JSON", message: "请求格式错误" }, 400);
        }
        if (payload.website && String(payload.website).trim() !== "") {
          return jsonResp({ ok: true, id: 0 }, 201);
        }
        const kind = String(payload.kind || "feature").trim();
        const title = String(payload.title || "").trim();
        const body = String(payload.body || "").trim();
        const firmware = String(payload.firmware || "").trim().slice(0, 64);
        const nickname = String(payload.nickname || "").trim().slice(0, 32) || "匿名手表玩家";

        if (!["bug", "feature", "question"].includes(kind)) {
          return jsonResp({ error: "INVALID_KIND", message: "请选择正确的反馈类型" }, 400);
        }
        if (title.length < 2 || title.length > 100) {
          return jsonResp({ error: "INVALID_TITLE", message: "标题需在 2 到 100 字之间" }, 400);
        }
        if (body.length < 4 || body.length > 2000) {
          return jsonResp({ error: "INVALID_BODY", message: "详细说明需在 4 到 2000 字之间" }, 400);
        }

        const ip = request.headers.get("CF-Connecting-IP") || "unknown";
        const clientHash = await sha256Hex(ip + ":o65m");
        const recent = await db
          .prepare(
            "SELECT COUNT(*) AS cnt FROM feedback_items WHERE client_hash = ? AND created_at >= strftime('%Y-%m-%dT%H:%M:%SZ', 'now', '-10 minutes')"
          )
          .bind(clientHash)
          .first();
        if (recent && Number(recent.cnt) >= 5) {
          return jsonResp({ error: "RATE_LIMITED", message: "提交太频繁了，请 10 分钟后再试" }, 429);
        }

        const res = await db
          .prepare(
            "INSERT INTO feedback_items (kind, title, body, firmware, nickname, client_hash) VALUES (?, ?, ?, ?, ?, ?)"
          )
          .bind(kind, title, body, firmware, nickname, clientHash)
          .run();

        return jsonResp({ ok: true, id: res.meta ? res.meta.last_row_id : 0 }, 201);
      }

      // POST /api/feedback/:id/vote
      const voteMatch = url.pathname.match(/^\/api\/feedback\/(\d+)\/vote$/);
      if (request.method === "POST" && voteMatch) {
        const id = Number(voteMatch[1]);
        await db.prepare("UPDATE feedback_items SET votes = votes + 1 WHERE id = ?").bind(id).run();
        const row = await db.prepare("SELECT id, votes FROM feedback_items WHERE id = ?").bind(id).first();
        if (!row) return jsonResp({ error: "NOT_FOUND" }, 404);
        return jsonResp({ ok: true, id: row.id, votes: row.votes });
      }

      // PATCH /api/feedback/:id (Admin status & reply update)
      const adminMatch = url.pathname.match(/^\/api\/feedback\/(\d+)$/);
      if (request.method === "PATCH" && adminMatch) {
        const token = env.ADMIN_TOKEN || "";
        const auth = request.headers.get("Authorization") || "";
        if (!token || auth !== `Bearer ${token}`) {
          return jsonResp({ error: "UNAUTHORIZED" }, 401);
        }
        const id = Number(adminMatch[1]);
        const payload = await request.json().catch(() => null);
        if (!payload || typeof payload !== "object") {
          return jsonResp({ error: "INVALID_JSON" }, 400);
        }
        const updates = [];
        const binds = [];
        if (payload.status !== undefined) {
          const st = String(payload.status);
          if (!["open", "in_progress", "done", "wontfix"].includes(st)) {
            return jsonResp({ error: "INVALID_STATUS" }, 400);
          }
          updates.push("status = ?");
          binds.push(st);
        }
        if (payload.admin_reply !== undefined) {
          updates.push("admin_reply = ?");
          binds.push(String(payload.admin_reply).slice(0, 1000));
        }
        if (!updates.length) return jsonResp({ error: "NOTHING_TO_UPDATE" }, 400);
        binds.push(id);
        await db.prepare(`UPDATE feedback_items SET ${updates.join(", ")} WHERE id = ?`).bind(...binds).run();
        return jsonResp({ ok: true, id });
      }

      return jsonResp({ error: "METHOD_NOT_ALLOWED" }, 405);
    } catch (err) {
      return jsonResp({ error: "INTERNAL_ERROR", message: String(err) }, 500);
    }
  },
};
"""


def rewrite_href(href: str, github_repo: str) -> str:
    if href.startswith(("http://", "https://", "#", "mailto:", "/")):
        return href
    if href in ("USER_GUIDE.md", "./USER_GUIDE.md", "docs/USER_GUIDE.md"):
        return "/user/"
    if href in ("DEVELOPER_GUIDE.md", "./DEVELOPER_GUIDE.md", "docs/DEVELOPER_GUIDE.md"):
        return "/dev/"
    if href in ("ROADMAP.md", "./ROADMAP.md", "docs/ROADMAP.md"):
        return "/roadmap/"
    if href.startswith("../"):
        rel = href[3:]
        kind = "tree" if rel.endswith("/") else "blob"
        return f"https://github.com/{github_repo}/{kind}/main/{rel}"
    return f"https://github.com/{github_repo}/blob/main/docs/{href}"


def render_inline(text: str, github_repo: str) -> str:
    tokens: list[str] = []

    def stash(html_chunk: str) -> str:
        idx = len(tokens)
        tokens.append(html_chunk)
        return f"\x00T{idx}\x00"

    def repl_code(m: re.Match[str]) -> str:
        return stash(f"<code>{html.escape(m.group(1))}</code>")

    text = re.sub(r"`([^`]+)`", repl_code, text)

    def repl_link(m: re.Match[str]) -> str:
        label = render_inline(m.group(1), github_repo)
        href = html.escape(rewrite_href(m.group(2).strip(), github_repo), quote=True)
        target = ' target="_blank" rel="noopener"' if href.startswith("http") else ""
        return stash(f'<a href="{href}"{target}>{label}</a>')

    text = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", repl_link, text)

    escaped = html.escape(text)
    escaped = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", escaped)

    for idx, chunk in enumerate(tokens):
        escaped = escaped.replace(f"\x00T{idx}\x00", chunk)
    return escaped


def render_markdown(md: str, github_repo: str) -> tuple[str, list[tuple[int, str, str]]]:
    lines = md.splitlines()
    out: list[str] = []
    toc: list[tuple[int, str, str]] = []
    i = 0
    sec_idx = 0

    def is_table_sep(line: str) -> bool:
        s = line.strip()
        return s.startswith("|") and bool(re.fullmatch(r"[|\s:\-]+", s))

    while i < len(lines):
        line = lines[i]
        stripped = line.strip()

        if not stripped:
            i += 1
            continue

        if stripped.lower().startswith("<details"):
            open_attr = " open" if "open" in stripped.lower() else ""
            i += 1
            summary_text = "展开详情"
            inner_lines: list[str] = []
            depth = 1
            while i < len(lines) and depth > 0:
                cur_s = lines[i].strip()
                low_s = cur_s.lower()
                if low_s.startswith("<details"):
                    depth += 1
                    inner_lines.append(lines[i])
                elif low_s.startswith("</details>"):
                    depth -= 1
                    if depth > 0:
                        inner_lines.append(lines[i])
                elif depth == 1 and low_s.startswith("<summary>") and low_s.endswith("</summary>"):
                    summary_text = cur_s[9:-10].strip()
                else:
                    inner_lines.append(lines[i])
                i += 1
            inner_html, _ = render_markdown("\n".join(inner_lines), github_repo)
            out.append(
                f'<details class="md-fold"{open_attr}><summary>{render_inline(summary_text, github_repo)}</summary>'
                f'<div class="md-fold-body">{inner_html}</div></details>'
            )
            continue

        if stripped.startswith("```"):
            lang = html.escape(stripped[3:].strip())
            code_lines: list[str] = []
            i += 1
            while i < len(lines) and not lines[i].strip().startswith("```"):
                code_lines.append(lines[i])
                i += 1
            i += 1
            code_html = html.escape("\n".join(code_lines))
            cls = f' class="language-{lang}"' if lang else ""
            out.append(
                f'<div class="code-wrap"><button class="copy-btn" type="button">复制</button>'
                f"<pre><code{cls}>{code_html}</code></pre></div>"
            )
            continue

        hm = re.match(r"^(#{1,4})\s+(.*)$", stripped)
        if hm:
            level = len(hm.group(1))
            raw_title = hm.group(2).strip()
            sec_idx += 1
            anchor = f"sec-{sec_idx}"
            if level in (2, 3):
                toc.append((level, anchor, re.sub(r"[`*]", "", raw_title)))
            out.append(
                f'<h{level} id="{anchor}">{render_inline(raw_title, github_repo)}</h{level}>'
            )
            i += 1
            continue

        if stripped.startswith(">"):
            bq: list[str] = []
            while i < len(lines) and lines[i].strip().startswith(">"):
                part = lines[i].strip()[1:].strip()
                if part:
                    bq.append(f"<p>{render_inline(part, github_repo)}</p>")
                i += 1
            out.append(f"<blockquote>{''.join(bq)}</blockquote>")
            continue

        if stripped.startswith("|") and i + 1 < len(lines) and is_table_sep(lines[i + 1]):
            headers = [c.strip() for c in stripped.strip("|").split("|")]
            i += 2
            rows: list[list[str]] = []
            while i < len(lines) and lines[i].strip().startswith("|"):
                rows.append([c.strip() for c in lines[i].strip().strip("|").split("|")])
                i += 1
            thead = "".join(f"<th>{render_inline(h, github_repo)}</th>" for h in headers)
            tbody = "".join(
                "<tr>" + "".join(f"<td>{render_inline(c, github_repo)}</td>" for c in r) + "</tr>"
                for r in rows
            )
            out.append(
                f'<div class="table-wrap"><table><thead><tr>{thead}</tr></thead>'
                f"<tbody>{tbody}</tbody></table></div>"
            )
            continue

        if re.match(r"^[-*]\s+", stripped) or re.match(r"^\d+\.\s+", stripped):
            ordered = bool(re.match(r"^\d+\.\s+", stripped))
            tag = "ol" if ordered else "ul"
            items: list[str] = []
            while i < len(lines):
                s = lines[i].strip()
                m_item = re.match(r"^(?:[-*]|\d+\.)\s+(.*)$", s)
                if not m_item:
                    break
                items.append(f"<li>{render_inline(m_item.group(1), github_repo)}</li>")
                i += 1
            out.append(f"<{tag}>{''.join(items)}</{tag}>")
            continue

        para: list[str] = []
        while i < len(lines):
            s = lines[i].strip()
            if (
                not s
                or s.startswith(("#", ">", "```", "|", "<details", "</details"))
                or re.match(r"^(?:[-*]|\d+\.)\s+", s)
            ):
                break
            para.append(s)
            i += 1
        out.append(f"<p>{render_inline(' '.join(para), github_repo)}</p>")

    return "\n".join(out), toc


def detect_version(repo_root: Path, override: str | None) -> str:
    if override:
        return override
    manifest = repo_root / "hrv_quickapp/src/manifest.json"
    if manifest.is_file():
        try:
            ver = json.loads(manifest.read_text(encoding="utf-8")).get("versionName")
            if ver:
                return f"v{ver}"
        except Exception:
            pass
    return "v1.2.13"


def render_shell(title: str, active: str, version: str, body: str, github_repo: str) -> str:
    def cls(name: str) -> str:
        return f"nav-pill active-{name}" if active == name else "nav-pill"

    return f"""\
<!DOCTYPE html>
<html lang="zh-CN">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>{html.escape(title)}</title>
  <link rel="stylesheet" href="/assets/site.css">
</head>
<body>
  <header class="topbar">
    <a class="brand" href="/">REDMI Watch 5 eSIM · o65m <span class="badge">{html.escape(version)}</span></a>
    <nav class="nav-links">
      <a class="{cls('user')}" href="/user/">普通用户指南</a>
      <a class="{cls('dev')}" href="/dev/">开发者文档</a>
      <a class="{cls('agent')}" href="/agent/">Agent 指南</a>
      <a class="{cls('roadmap')}" href="/roadmap/">开发计划</a>
      <a class="{cls('feedback')}" href="/feedback/">提建议 / 报 Bug</a>
      <a class="{cls('releases')}" href="/releases/">Releases 下载</a>
      <button id="theme-toggle" class="theme-btn" type="button">深浅切换</button>
    </nav>
  </header>
  {body}
  <footer>
    REDMI Watch 5 eSIM (o65m · 3.110.078) · Hosted on Cloudflare Pages + D1 ·
    <a href="https://github.com/{html.escape(github_repo)}" target="_blank" rel="noopener">GitHub</a> ·
    <a href="/manifest.json">Store Manifest</a>
  </footer>
  <script src="/assets/site.js"></script>
</body>
</html>
"""


def render_feedback_page(github_repo: str) -> str:
    gh_issues = html.escape(f"https://github.com/{github_repo}/issues/new", quote=True)
    return f"""\
  <main class="fb-wrap">
    <section class="fb-panel">
      <h1 style="margin:0 0 8px;font-size:26px;">反馈与许愿池（无需 GitHub 账号）</h1>
      <p style="margin:0 0 18px;color:var(--muted);font-size:14.5px;">
        遇到手表 Bug、想要新功能或某个插件，直接在这里留言即可；也可以给别人的建议点 <strong>👍 顶一下</strong>，票数高的会优先排进 <a href="/roadmap/">开发计划</a>。
      </p>
      <form id="fb-form">
        <input class="hp-field" type="text" name="website" tabindex="-1" autocomplete="off">
        <div class="fb-grid">
          <div>
            <label class="fb-label" for="fb-kind">反馈类型</label>
            <select id="fb-kind" class="field-select" required>
              <option value="feature">✨ 功能许愿 / 新插件想法</option>
              <option value="bug">🐛 Bug 反馈 / 闪退重启</option>
              <option value="question">❓ 使用求助 / 疑问</option>
            </select>
          </div>
          <div>
            <label class="fb-label" for="fb-fw">固件或模块版本（选填）</label>
            <input id="fb-fw" class="field-input" type="text" maxlength="64" placeholder="例如：clean_mod / sleep_h4">
          </div>
          <div>
            <label class="fb-label" for="fb-nick">你的昵称（选填）</label>
            <input id="fb-nick" class="field-input" type="text" maxlength="32" placeholder="匿名手表玩家">
          </div>
        </div>
        <div style="margin-bottom:12px;">
          <label class="fb-label" for="fb-title">一句话标题（必填）</label>
          <input id="fb-title" class="field-input" type="text" minlength="2" maxlength="100" required placeholder="例如：希望呼吸模块支持自定义吸呼秒数">
        </div>
        <div style="margin-bottom:14px;">
          <label class="fb-label" for="fb-body">详细说明（必填）</label>
          <textarea id="fb-body" class="field-textarea" rows="4" minlength="4" maxlength="2000" required placeholder="描述你想要的功能，或者遇到 Bug 前后做了什么操作..."></textarea>
        </div>
        <div style="display:flex;align-items:center;gap:12px;flex-wrap:wrap;">
          <button id="fb-submit" class="btn-primary" type="submit">提交反馈</button>
          <a href="{gh_issues}" target="_blank" rel="noopener" style="font-size:13.5px;color:var(--muted);">有 GitHub 账号？也可以直接去 GitHub Issues →</a>
        </div>
        <div id="fb-msg" class="fb-msg"></div>
      </form>
    </section>

    <section>
      <div class="fb-toolbar">
        <div class="tab-group" id="status-tabs">
          <button class="tab-btn active" data-status="" type="button">全部</button>
          <button class="tab-btn" data-status="open" type="button">待处理</button>
          <button class="tab-btn" data-status="in_progress" type="button">处理中</button>
          <button class="tab-btn" data-status="done" type="button">已完成</button>
        </div>
        <div class="tab-group" id="sort-tabs">
          <button class="tab-btn active" data-sort="votes" type="button">按热度</button>
          <button class="tab-btn" data-sort="newest" type="button">按最新</button>
        </div>
      </div>
      <div id="fb-list"><p style="color:var(--muted);">正在加载大家提交的反馈...</p></div>
    </section>
  </main>
  <script>
  (function () {{
    var curStatus = "";
    var curSort = "votes";
    var listEl = document.getElementById("fb-list");
    var msgEl = document.getElementById("fb-msg");
    var form = document.getElementById("fb-form");
    var submitBtn = document.getElementById("fb-submit");
    var kindLabel = {{ bug: "🐛 Bug", feature: "✨ 许愿", question: "❓ 求助" }};
    var statusLabel = {{ open: "待处理", in_progress: "处理中", done: "已完成", wontfix: "暂不计划" }};

    function esc(s) {{
      return String(s || "").replace(/[&<>"']/g, function (c) {{
        return {{ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }}[c];
      }});
    }}

    function votedSet() {{
      try {{ return JSON.parse(localStorage.getItem("o65m-voted") || "{{}}"); }}
      catch (e) {{ return {{}}; }}
    }}

    function loadList() {{
      var qs = "?sort=" + encodeURIComponent(curSort) + (curStatus ? "&status=" + encodeURIComponent(curStatus) : "");
      fetch("/api/feedback" + qs)
        .then(function (r) {{ return r.json().then(function (d) {{ return {{ ok: r.ok, data: d }}; }}); }})
        .then(function (res) {{
          if (!res.ok) {{
            listEl.innerHTML = '<div class="fb-panel"><p style="margin:0;color:var(--muted);">在线反馈库尚未完成 D1 绑定（' + esc(res.data.message || res.data.error) + '）。临时可前往 <a href="{gh_issues}" target="_blank" rel="noopener">GitHub Issues</a> 提交。</p></div>';
            return;
          }}
          var items = res.data.items || [];
          if (!items.length) {{
            listEl.innerHTML = '<div class="fb-panel"><p style="margin:0;color:var(--muted);">暂时还没有这一分类的反馈，快来当第一个提交想法的人吧！</p></div>';
            return;
          }}
          var voted = votedSet();
          listEl.innerHTML = items.map(function (it) {{
            var isVoted = !!voted[it.id];
            var fw = it.firmware ? '<span>固件/模块：' + esc(it.firmware) + '</span>' : '';
            var reply = it.admin_reply ? '<div class="fb-reply"><strong>作者回复：</strong>' + esc(it.admin_reply) + '</div>' : '';
            return '<div class="fb-item">' +
              '<button class="vote-btn' + (isVoted ? ' voted' : '') + '" data-id="' + it.id + '" type="button">👍<br>' + Number(it.votes || 0) + '</button>' +
              '<div style="flex:1;min-width:0;">' +
                '<div class="fb-meta">' +
                  '<span class="pill pill-' + esc(it.kind) + '">' + (kindLabel[it.kind] || esc(it.kind)) + '</span>' +
                  '<span class="pill pill-' + esc(it.status) + '">' + (statusLabel[it.status] || esc(it.status)) + '</span>' +
                  '<span>' + esc(it.nickname) + '</span>' + fw +
                  '<span>' + esc((it.created_at || "").slice(0, 10)) + '</span>' +
                '</div>' +
                '<h3 style="margin:0 0 6px;font-size:16.5px;">' + esc(it.title) + '</h3>' +
                '<p style="margin:0;font-size:14px;color:var(--muted);white-space:pre-wrap;">' + esc(it.body) + '</p>' +
                reply +
              '</div></div>';
          }}).join("");

          listEl.querySelectorAll(".vote-btn").forEach(function (btn) {{
            btn.addEventListener("click", function () {{
              var id = btn.getAttribute("data-id");
              var v = votedSet();
              if (v[id]) return;
              fetch("/api/feedback/" + id + "/vote", {{ method: "POST" }})
                .then(function (r) {{ return r.json(); }})
                .then(function (d) {{
                  if (d && d.ok) {{
                    v[id] = true;
                    localStorage.setItem("o65m-voted", JSON.stringify(v));
                    btn.classList.add("voted");
                    btn.innerHTML = "👍<br>" + d.votes;
                  }}
                }});
            }});
          }});
        }})
        .catch(function () {{
          listEl.innerHTML = '<div class="fb-panel"><p style="margin:0;color:var(--muted);">本地静态预览模式下无法连接 Cloudflare D1 API，部署到 Cloudflare Pages 并绑定 <code>FEEDBACK_DB</code> 后即可在线收发反馈。</p></div>';
        }});
    }}

    document.querySelectorAll("#status-tabs .tab-btn").forEach(function (b) {{
      b.addEventListener("click", function () {{
        document.querySelectorAll("#status-tabs .tab-btn").forEach(function (x) {{ x.classList.remove("active"); }});
        b.classList.add("active");
        curStatus = b.getAttribute("data-status") || "";
        loadList();
      }});
    }});
    document.querySelectorAll("#sort-tabs .tab-btn").forEach(function (b) {{
      b.addEventListener("click", function () {{
        document.querySelectorAll("#sort-tabs .tab-btn").forEach(function (x) {{ x.classList.remove("active"); }});
        b.classList.add("active");
        curSort = b.getAttribute("data-sort") || "votes";
        loadList();
      }});
    }});

    form.addEventListener("submit", function (ev) {{
      ev.preventDefault();
      submitBtn.disabled = true;
      msgEl.textContent = "正在提交...";
      msgEl.style.color = "var(--muted)";
      fetch("/api/feedback", {{
        method: "POST",
        headers: {{ "Content-Type": "application/json" }},
        body: JSON.stringify({{
          kind: document.getElementById("fb-kind").value,
          firmware: document.getElementById("fb-fw").value,
          nickname: document.getElementById("fb-nick").value,
          title: document.getElementById("fb-title").value,
          body: document.getElementById("fb-body").value,
          website: form.querySelector("input[name=website]").value
        }})
      }})
        .then(function (r) {{ return r.json().then(function (d) {{ return {{ ok: r.ok, data: d }}; }}); }})
        .then(function (res) {{
          submitBtn.disabled = false;
          if (res.ok) {{
            msgEl.textContent = "提交成功！感谢反馈，已加入公开反馈墙。";
            msgEl.style.color = "var(--user-accent)";
            form.reset();
            loadList();
          }} else {{
            msgEl.textContent = res.data.message || "提交失败，请稍后重试。";
            msgEl.style.color = "#ef4444";
          }}
        }})
        .catch(function () {{
          submitBtn.disabled = false;
          msgEl.textContent = "网络请求失败（本地预览模式无后端 API）。";
          msgEl.style.color = "#ef4444";
        }});
    }});

    loadList();
  }})();
  </script>"""


def render_releases_page(github_repo: str, ver: str) -> str:
    gh_latest = html.escape(f"https://github.com/{github_repo}/releases/latest", quote=True)
    gh_dl_base = (
        f"https://github.com/{github_repo}/releases/download/{ver}"
        if ver.startswith("v")
        else f"https://github.com/{github_repo}/releases/latest"
    )
    full_items = [
        (
            "公开主力版（HyperOS 4 杂交 · 深度续航治理 + 全量热图标零解压）",
            "3.110.078_o65m_os4.zip",
            "全套 HyperOS 4 视听与原生 App 资源（含 829 枚零解压热图标 + 255KB 字体缓存 + 内置精简 OS 4 呼吸）+ 上游低功耗 Canopus（解锁 AP 深睡）+ 关闭离线/DVFS/RIL 冗余日志 + 节能 HRV + GNSS 完整修复，最稳最省电。",
        ),
        (
            "极客满血版（HyperOS 4 杂交 · 深度续航治理 + Tileview 优化 + 调试桥）",
            "3.110.078_o65m_os4_private.zip",
            "在主力版全部低功耗优化基础上叠加 Tileview 零透明混合、激进遥测裁剪、按需唤醒调试桥钩子与骑行心率广播（已恢复原厂 16ms 触控保续航；亮屏升频改由商店独立模块 cpu_freq v2.0.0 按需开启）。",
        ),
    ]
    full_cards = []
    for title, fname, desc in full_items:
        dl_url = html.escape(
            f"{gh_dl_base}/{fname}" if ver.startswith("v") else gh_latest,
            quote=True,
        )
        full_cards.append(
            f'<div class="rel-item">'
            f'<div><span class="rel-tag">全量包 · GitHub</span>'
            f'<h3>{html.escape(title)}</h3>'
            f'<div class="rel-meta"><code>{html.escape(fname)}</code><br>{html.escape(desc)}</div></div>'
            f'<div class="rel-actions"><a class="rel-btn" href="{dl_url}" target="_blank" rel="noopener">从 GitHub 下载全量包 →</a></div>'
            f'</div>'
        )
    full_cards_html = "\n        ".join(full_cards)

    return f"""\
  <main class="rel-wrap">
    <section class="rel-card">
      <div style="display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;">
        <div>
          <h1 style="margin:0 0 6px;font-size:25px;">固件与增量包下载（{html.escape(ver)}）</h1>
          <p style="margin:0;color:var(--muted);font-size:14.5px;">
            两档均内置 HRV、GNSS 修复和 Canopus 商店。<strong>首次安装、切换档位、版本不在名单中或不确定代码与资源是否完整</strong>时，请选对应的<strong>全量包</strong>。
          </p>
        </div>
        <a class="rel-btn-sec" href="{gh_latest}" target="_blank" rel="noopener">前往 GitHub Releases 全部资产 →</a>
      </div>
    </section>

    <section class="rel-card">
      <h2 style="margin:0 0 6px;font-size:20px;">一、全量固件包（GitHub Releases）</h2>
      <p style="margin:0;color:var(--muted);font-size:14px;">完整固件包约 160 MB，包含全部分区，托管于 GitHub Releases（另有其余变体、RPK 快应用与 <code>SHA256SUMS.txt</code>）。</p>
      <div class="rel-grid">
        {full_cards_html}
      </div>
    </section>

    <section class="rel-card">
      <div style="display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;margin-bottom:10px;">
        <div>
          <h2 style="margin:0 0 4px;font-size:20px;">二、Code Slim 增量包（本站直连下载）</h2>
          <p style="margin:0;color:var(--muted);font-size:14px;">每包小于 25 MiB。请核对代码和资源的共同适用版本。仅代码更新也需要完整资源。</p>
        </div>
        <div class="tab-group" id="ota-mode-tabs">
          <button class="tab-btn active" data-mode="" type="button">全部</button>
          <button class="tab-btn" data-mode="slim" type="button">Code Slim 热更包</button>
        </div>
      </div>
      <div id="ota-list" class="rel-grid">
        <p style="color:var(--muted);margin:0;">正在加载本站增量包清单 <code>/ota/manifest.json</code>...</p>
      </div>
      <div id="ota-gh-fallback" style="margin-top:14px;"></div>
    </section>
  </main>
  <script>
  (function () {{
    var listEl = document.getElementById("ota-list");
    var fbEl = document.getElementById("ota-gh-fallback");
    var tabsEl = document.getElementById("ota-mode-tabs");
    var allPkgs = [];
    var currentMode = "";

    function esc(s) {{
      return String(s || "").replace(/[&<>"]/g, function (c) {{
        return {{"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}}[c];
      }});
    }}
    function fmtMb(bytes) {{
      return (Number(bytes || 0) / (1024 * 1024)).toFixed(2) + " MiB";
    }}
    function friendlyName(name) {{
      if (name.indexOf("o65m_os4_private_code_slim") >= 0) return "极客满血版 Private 增量包";
      if (name.indexOf("o65m_os4_code_slim") >= 0) return "公开主力版 OS4 增量包";
      if (name.indexOf("mod-hybrid-dangerous_code_slim") >= 0) return "Hybrid-Dangerous 仅代码热更（旧命名）";
      if (name.indexOf("clean_mod-hybrid-os4_code_slim") >= 0) return "稳妥日常 HyperOS 4 杂交仅代码热更（旧命名）";
      if (name.indexOf("mod-hybrid-private_code_slim") >= 0) return "Hybrid-Private 增量包（旧命名）";
      return name;
    }}
    function render() {{
      var items = allPkgs.filter(function (p) {{ return !currentMode || p.mode === currentMode; }});
      if (!items.length) {{
        listEl.innerHTML = '<p style="color:var(--muted);margin:0;">当前筛选下暂无增量包，可前往 <a href="{gh_latest}" target="_blank" rel="noopener">GitHub Releases</a> 查看。</p>';
        return;
      }}
      listEl.innerHTML = items.map(function (p) {{
        var badge = p.mode === "slim" ? "Slim · 本站直连" : "DDelta · 本站直连";
        var base = p.resource_base_tag;
        var exact = !!p.code_base_tag;
        var ctags = Array.isArray(p.compatible_from_tags) ? p.compatible_from_tags.filter(Boolean) : [];
        if (exact) {{
          var code = p.code_compatible_from_tags || [];
          var resources = p.resource_compatible_from_tags || [];
          ctags = ctags.filter(function(t) {{ return code.includes(t) && resources.includes(t); }});
          if (!ctags.length) return '<p>代码和资源没有共同适用版本，请使用全量包。</p>';
        }}
        var compat = ctags.join("、") || base || "";
        var hint = "资源基线未核实，请使用全量包";
        if (p.resource_mode === "omitted") hint = "资源差分超限，获取新版资源请使用全量包";
        if (compat && p.resource_mode === "delta") hint = "含资源差分 · 适用版本：同档 " + compat;
        if (compat && p.resource_mode === "unchanged") hint = "仅代码更新 · 适用版本：同档 " + compat + "（资源层一致）";
        if (exact) {{
          var kind = p.code_mode === "unchanged" ? "仅资源更新" :
            (p.resource_mode === "delta" ? "代码与资源更新" : "仅代码更新");
          hint = kind + " · 仅限同档完整基线 " + compat + "，无法确认请用全量包";
        }}
        var shaShort = p.sha256 ? p.sha256.slice(0, 12) : "";
        return (
          '<div class="rel-item">' +
            '<div>' +
              '<span class="rel-tag">' + esc(badge) + '</span>' +
              '<h3>' + esc(friendlyName(p.name)) + '</h3>' +
              '<div class="rel-meta"><code>' + esc(p.name) + '</code><br>' +
              '<strong>' + esc(hint) + '</strong><br>' +
              '体积：<strong>' + esc(fmtMb(p.size)) + '</strong>' +
              (shaShort ? ' · SHA-256: <code>' + esc(shaShort) + '…</code>' : '') + '</div>' +
            '</div>' +
            '<div class="rel-actions">' +
              '<a class="rel-btn" href="' + esc(p.pages_url || ("/ota/" + p.name)) + '" download>本站直连下载</a>' +
              (p.github_url ? '<a class="rel-btn-sec" href="' + esc(p.github_url) + '" target="_blank" rel="noopener">GitHub 备用</a>' : '') +
            '</div>' +
          '</div>'
        );
      }}).join("");
    }}

    tabsEl.addEventListener("click", function (e) {{
      var btn = e.target.closest("button[data-mode]");
      if (!btn) return;
      currentMode = btn.getAttribute("data-mode") || "";
      tabsEl.querySelectorAll("button").forEach(function (b) {{ b.classList.toggle("active", b === btn); }});
      render();
    }});

    function loadManifest() {{
      return fetch("/ota/manifest.json", {{ cache: "no-store" }})
        .then(function (r) {{ if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); }})
        .catch(function () {{
          return fetch("https://canopus-store-o65m.pages.dev/ota/manifest.json", {{ cache: "no-store" }})
            .then(function (r) {{ if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); }});
        }});
    }}
    loadManifest()
      .then(function (data) {{
        allPkgs = Array.isArray(data.packages) ? data.packages : [];
        render();
        if (Array.isArray(data.skipped) && data.skipped.length) {{
          fbEl.textContent = data.skipped.map(function (p) {{
            return p.variant + (p.status === "unchanged" ? " 与同档 " + p.code_base_tag + " 的固件一致，无需重刷" : " 请使用全量包");
          }}).join(" · ");
        }}
        var ghOnly = Array.isArray(data.github_only) ? data.github_only : [];
        if (ghOnly.length) {{
          fbEl.innerHTML =
            '<p class="rel-meta" style="margin:0;">超过 25 MiB 体积上限的实验/杂交增量包仅托管于 GitHub Releases：' +
            ghOnly.map(function (p) {{
              return '<a href="' + esc(p.github_url) + '" target="_blank" rel="noopener"><code>' + esc(p.name) + '</code> (' + esc(fmtMb(p.size)) + ')</a>';
            }}).join(" · ") + '</p>';
        }}
      }})
      .catch(function () {{
        listEl.innerHTML =
          '<p style="color:var(--muted);margin:0;">当前版本尚未生成本站增量包清单（<code>/ota/manifest.json</code>），请先前往 <a href="{gh_latest}" target="_blank" rel="noopener">GitHub Releases</a> 下载。</p>';
      }});
  }})();
  </script>"""


def build_site(repo_root: Path, out_dir: Path, github_repo: str, version: str | None = None) -> None:
    ver = detect_version(repo_root, version)
    user_md = (repo_root / "docs/USER_GUIDE.md").read_text(encoding="utf-8")
    dev_md = (repo_root / "docs/DEVELOPER_GUIDE.md").read_text(encoding="utf-8")
    roadmap_md = (repo_root / "docs/ROADMAP.md").read_text(encoding="utf-8")
    agent_md = (repo_root / "docs/CODING_AGENT_GUIDE.md").read_text(encoding="utf-8")

    for sub in ("assets", "user", "dev", "agent", "roadmap", "releases", "feedback"):
        (out_dir / sub).mkdir(parents=True, exist_ok=True)

    (out_dir / "assets/site.css").write_text(SITE_CSS, encoding="utf-8")
    (out_dir / "assets/site.js").write_text(SITE_JS, encoding="utf-8")
    (out_dir / "_worker.js").write_text(WORKER_JS, encoding="utf-8")

    landing_body = f"""\
  <main>
    <section class="hero">
      <h1>REDMI Watch 5 eSIM (<code>o65m</code>) 文档与社区中心</h1>
      <p>面向日常玩家与底层开发者的清晰双端文档站，附带公开开发进度与免登录反馈许愿池，由 Cloudflare Pages + D1 免费边缘服务驱动，国内直连流畅。</p>
    </section>
    <section class="cards">
      <a class="card user" href="/user/">
        <div>
          <span class="card-tag">FOR USERS · 普通用户</span>
          <h2>普通用户指南</h2>
          <p>零底层术语，按步骤选对稳定固件、装好模块商店，并了解安全模式自救方案。</p>
          <ul>
            <li>30 秒选固件（公开主力版 <code>os4</code> vs 极客满血版 <code>os4_private</code>）</li>
            <li>Canopus Store 禁用/卸载与 H4 健康三件套（睡眠/压力/呼吸）</li>
            <li>录音机高速导出（手机 Termux 零依赖直收）</li>
            <li>防变砖安全模式与单组件紧急开关</li>
          </ul>
        </div>
        <span class="card-cta">进入普通用户指南 →</span>
      </a>
      <a class="card dev" href="/dev/">
        <div>
          <span class="card-tag">FOR DEVELOPERS · 开发者</span>
          <h2>开发者文档</h2>
          <p>深入 o65m 硬件与 NuttX 约束、固件字节补丁、WAMR 调试桥与 Canopus ABI 2 模块开发。</p>
          <ul>
            <li>AP / Sensor / ROMFS 补丁地址与 MPU 深睡审计</li>
            <li>Canopus ABI 2 原生模块与 MASS 离线打包/安装</li>
            <li>RFCOMM SPP 控制台探测与 q65/grasslte 资源移植</li>
            <li>全套逆向分析与排障档案索引</li>
          </ul>
        </div>
        <span class="card-cta">进入开发者文档 →</span>
      </a>
      <a class="card agent" href="/agent/">
        <div>
          <span class="card-tag">FOR CODING AGENTS · AI 协作</span>
          <h2>Coding Agent 指南</h2>
          <p>用 Claude Code / Cursor / Codex / Antigravity 参与开发？直接投喂这份全仓上下文。</p>
          <ul>
            <li>10 秒开箱即用的 Agent 投喂 Prompt 模板</li>
            <li>按任务类型路由必读文件，不浪费上下文窗口</li>
            <li>o65m 硬件红线、NuttX 禁忌与本地测试门槛</li>
          </ul>
        </div>
        <span class="card-cta">进入 Coding Agent 指南 →</span>
      </a>
      <a class="card road" href="/roadmap/">
        <div>
          <span class="card-tag">ROADMAP · 进度追踪</span>
          <h2>开发计划与进度</h2>
          <p>一览已完成项、正在推进的稳定性排查与 H4 原生健康套件实测进度，以及后续规划。</p>
          <ul>
            <li>已发布能力与实机验证清单</li>
            <li>P0/P1 进行中任务实时状态</li>
            <li>后续规划与生态扩展方向</li>
          </ul>
        </div>
        <span class="card-cta">查看开发计划 →</span>
      </a>
      <a class="card fb" href="/feedback/">
        <div>
          <span class="card-tag">COMMUNITY · 无需注册</span>
          <h2>提建议 / 报 Bug</h2>
          <p>不会用 GitHub Issues？直接在这里提交 Bug 或功能许愿，也可以给喜欢的想法点赞顶上去。</p>
          <ul>
            <li>免登录 10 秒提交反馈与许愿</li>
            <li>公开反馈墙 + 点赞排序</li>
            <li>作者官方状态更新与回复</li>
          </ul>
        </div>
        <span class="card-cta">去反馈与许愿池 →</span>
      </a>
    </section>
    <section class="quick-bar">
      <a class="quick-link" href="/releases/">📦 全量固件与增量包下载</a>
      <a class="quick-link" href="/manifest.json">🧩 Canopus Store 清单 (manifest.json)</a>
      <a class="quick-link" href="https://github.com/{html.escape(github_repo)}/blob/main/docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md" target="_blank" rel="noopener">🛠 Canopus 模块开发手册</a>
      <a class="quick-link" href="https://github.com/{html.escape(github_repo)}/tree/main/analysis" target="_blank" rel="noopener">🔬 逆向分析档案 (analysis/)</a>
    </section>
  </main>"""

    (out_dir / "index.html").write_text(
        render_shell("REDMI Watch 5 eSIM (o65m) 文档与社区中心", "home", ver, landing_body, github_repo),
        encoding="utf-8",
    )

    for slug, page_title, md_text in (
        ("user", "普通用户指南 · REDMI Watch 5 eSIM (o65m)", user_md),
        ("dev", "开发者文档 · REDMI Watch 5 eSIM (o65m)", dev_md),
        ("agent", "Coding Agent 协作指南 · REDMI Watch 5 eSIM (o65m)", agent_md),
        ("roadmap", "开发计划与进度 · REDMI Watch 5 eSIM (o65m)", roadmap_md),
    ):
        article_html, toc = render_markdown(md_text, github_repo)
        toc_items = "\n".join(
            f'<li class="toc-h{lvl}"><a href="#{aid}">{html.escape(label)}</a></li>'
            for lvl, aid, label in toc
        )
        doc_body = f"""\
  <main class="layout">
    <aside class="sidebar">
      <input id="doc-search" class="search-input" type="search" placeholder="筛选本页目录...">
      <p class="toc-title">本页目录</p>
      <ul class="toc">{toc_items}</ul>
    </aside>
    <article class="doc">{article_html}</article>
  </main>"""
        (out_dir / slug / "index.html").write_text(
            render_shell(page_title, slug, ver, doc_body, github_repo),
            encoding="utf-8",
        )

    (out_dir / "releases/index.html").write_text(
        render_shell(
            "固件与增量包下载 · REDMI Watch 5 eSIM (o65m)",
            "releases",
            ver,
            render_releases_page(github_repo, ver),
            github_repo,
        ),
        encoding="utf-8",
    )

    (out_dir / "feedback/index.html").write_text(
        render_shell(
            "反馈与许愿池 · REDMI Watch 5 eSIM (o65m)",
            "feedback",
            ver,
            render_feedback_page(github_repo),
            github_repo,
        ),
        encoding="utf-8",
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Build dual-audience Cloudflare Pages docs site")
    parser.add_argument("--repo-root", type=Path, default=Path("."))
    parser.add_argument("--out-dir", type=Path, default=Path("docs_site_dist"))
    parser.add_argument("--github-repo", default=DEFAULT_GITHUB_REPO)
    parser.add_argument("--version", default=None)
    args = parser.parse_args()
    build_site(args.repo_root.resolve(), args.out_dir.resolve(), args.github_repo, args.version)
    print(f"Built Cloudflare Pages docs site in {args.out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
