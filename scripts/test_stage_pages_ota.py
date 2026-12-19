import json
import tempfile
import unittest
from pathlib import Path

from scripts.stage_pages_ota import audit_pages_dir_size_limit, stage_ota_for_pages


class TestStagePagesOta(unittest.TestCase):
    def test_stages_under_limit_and_skips_hybrid_oversize(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ota_dir = root / "out"
            pages_dir = root / "pages_dist"
            ota_dir.mkdir()
            pages_dir.mkdir()

            (ota_dir / "3.110.078_o65m_debloat_canopus_gnss_clean_mod_slim.zip").write_bytes(b"A" * 512)
            (ota_dir / "3.110.078_o65m_debloat_canopus_gnss_clean_mod_ddelta.zip").write_bytes(b"B" * 256)
            (ota_dir / "3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-private_slim.zip").write_bytes(b"C" * 16384)

            manifest = stage_ota_for_pages(
                ota_dir=ota_dir,
                pages_dir=pages_dir,
                release_tag="v1.3.12",
                github_repo="xxvinciaxx/RedmiWatch5-ReserchNote",
                pages_base_url="https://canopus-store-o65m.pages.dev",
                max_bytes=8192,
            )

            self.assertEqual(manifest["hosted_count"], 2)
            self.assertEqual(manifest["fallback_only_count"], 1)
            self.assertTrue((pages_dir / "ota/3.110.078_o65m_debloat_canopus_gnss_clean_mod_slim.zip").is_file())
            self.assertFalse((pages_dir / "ota/3.110.078_o65m_hrv_debloat_canopus_gnss_mod-hybrid-private_slim.zip").is_file())
            saved = json.loads((pages_dir / "ota/manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(saved["hosted_count"], 2)
            self.assertEqual(audit_pages_dir_size_limit(pages_dir, max_bytes=8192), [])

    def test_fails_when_non_hybrid_exceeds_limit(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ota_dir = root / "out"
            pages_dir = root / "pages_dist"
            ota_dir.mkdir()
            pages_dir.mkdir()

            (ota_dir / "3.110.078_o65m_base_mod_slim.zip").write_bytes(b"X" * 16384)

            with self.assertRaises(RuntimeError):
                stage_ota_for_pages(
                    ota_dir=ota_dir,
                    pages_dir=pages_dir,
                    release_tag="v1.3.12",
                    github_repo="xxvinciaxx/RedmiWatch5-ReserchNote",
                    pages_base_url="https://canopus-store-o65m.pages.dev",
                    max_bytes=8192,
                    fail_on_non_hybrid_oversize=True,
                )


if __name__ == "__main__":
    unittest.main()
