import tempfile
import unittest
from pathlib import Path

from scripts.build_docs_site import build_site


class TestBuildDocsSite(unittest.TestCase):
    def test_build_site_preserves_store_files_and_renders_all_pages(self) -> None:
        repo_root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            (out / "manifest.json").write_text('{"ok": true}\n', encoding="utf-8")

            build_site(repo_root, out, "xxvinciaxx/RedmiWatch5-ReserchNote", "v1.2.13")

            for rel in (
                "index.html",
                "user/index.html",
                "dev/index.html",
                "agent/index.html",
                "roadmap/index.html",
                "releases/index.html",
                "feedback/index.html",
                "_worker.js",
                "assets/site.css",
                "assets/site.js",
            ):
                self.assertTrue((out / rel).is_file(), f"missing {rel}")

            self.assertEqual((out / "manifest.json").read_text(encoding="utf-8"), '{"ok": true}\n')

            landing = (out / "index.html").read_text(encoding="utf-8")
            user_html = (out / "user/index.html").read_text(encoding="utf-8")
            dev_html = (out / "dev/index.html").read_text(encoding="utf-8")
            agent_html = (out / "agent/index.html").read_text(encoding="utf-8")
            road_html = (out / "roadmap/index.html").read_text(encoding="utf-8")
            rel_html = (out / "releases/index.html").read_text(encoding="utf-8")
            fb_html = (out / "feedback/index.html").read_text(encoding="utf-8")
            worker_js = (out / "_worker.js").read_text(encoding="utf-8")

            for path in ("/user/", "/dev/", "/agent/", "/roadmap/", "/releases/", "/feedback/"):
                self.assertIn(path, landing)
            self.assertIn("sleep_h4", user_html)
            self.assertIn("0x60D699A0", dev_html)
            self.assertIn("Coding Agent", agent_html)
            self.assertIn("开发计划与进度", road_html)
            self.assertIn("全量固件包", rel_html)
            self.assertIn("3.110.078_o65m_os4.zip", rel_html)
            self.assertIn("3.110.078_o65m_os4_private.zip", rel_html)
            self.assertNotIn("3.110.078_o65m_os4_lab.zip", rel_html)
            self.assertIn("/ota/manifest.json", rel_html)
            self.assertIn("代码和资源的共同适用版本", rel_html)
            self.assertIn("p.code_compatible_from_tags", rel_html)
            self.assertIn("p.resource_compatible_from_tags", rel_html)
            self.assertNotIn("三档均内置", rel_html)
            self.assertIn("/api/feedback", fb_html)
            self.assertIn("FEEDBACK_DB", worker_js)
            self.assertIn("env.ASSETS.fetch", worker_js)
            self.assertNotIn("db.exec(", worker_js)
            self.assertIn("db.prepare(SCHEMA_SQL).run()", worker_js)


if __name__ == "__main__":
    unittest.main()
