"""Check macOS packaging option parsing before any toolchain or artifact work."""
from pathlib import Path
import subprocess
import unittest

SCRIPTS = Path(__file__).resolve().parents[1] / "app/scripts"


class MacOSLightOptionsTests(unittest.TestCase):
    def test_light_aliases_are_accepted_by_packaging_and_verification(self):
        for script in ("create_macos_bundle.sh", "create_dmg.sh", "verify_macos_release.sh"):
            for flag in ("-Light", "--light"):
                with self.subTest(script=script, flag=flag):
                    result = subprocess.run(["bash", str(SCRIPTS / script), flag, "--help"],
                                            capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("Usage:", result.stdout)

    def test_light_remains_additive_to_existing_bundle_variants(self):
        for script in ("create_macos_bundle.sh", "create_dmg.sh"):
            for variant in ("--intel", "--m1", "--m2", "--all", "--default"):
                with self.subTest(script=script, variant=variant):
                    result = subprocess.run(["bash", str(SCRIPTS / script), variant, "-Light", "--help"],
                                            capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
