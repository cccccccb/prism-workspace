"""Synthetic filesystem tests; never touch real WSL artifacts or the Pi."""

import importlib.util
import gzip
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "cleanup-wsl.py"
SPEC = importlib.util.spec_from_file_location("cleanup_wsl", SCRIPT)
cleanup = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = cleanup
SPEC.loader.exec_module(cleanup)
REAL_PROCESS_REFERENCES = cleanup.process_references


class CleanupTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name) / "build" / "prism"
        self.root.mkdir(parents=True)
        self.addCleanup(patch.stopall)
        patch.object(cleanup, "BUILD_ROOT", self.root).start()
        patch.object(cleanup, "process_references", return_value=([], [])).start()

    def tree(self, name="validation/old-tooling/build"):
        target = self.root / name
        (target / "empty").mkdir(parents=True)
        (target / "nested").mkdir()
        (target / "nested" / "probe").write_bytes(b"synthetic ELF\0payload\n")
        (target / "nested" / "probe").chmod(0o751)
        (target / "manifest.json").write_text('{"fixture":true}\n')
        return target

    def arguments(self, command, target, *extra):
        return cleanup.parser().parse_args([command, str(target), *extra])

    def tar(self, target, prefix="", extra=False):
        archive = target.parent / "payload.tar.gz"
        with tarfile.open(archive, "w:gz") as stream:
            for path in sorted(target.rglob("*")):
                name = path.relative_to(target).as_posix()
                if prefix:
                    name = prefix + "/" + name
                stream.add(path, arcname=name, recursive=False)
            if extra:
                data = b"retained runtime log\n"
                member = tarfile.TarInfo("captured/runtime.log")
                member.size = len(data)
                stream.addfile(member, io.BytesIO(data))
        return archive

    def restore(self, marker):
        value = json.loads(Path(marker).read_text())
        subprocess.run(value["prepare_restore"], check=True, capture_output=True)
        for command in value["prepare_directories"]:
            subprocess.run(command, check=True, capture_output=True)
        previous_mask = os.umask(0o077)
        try:
            subprocess.run(value["restore_command"], check=True, capture_output=True)
        finally:
            os.umask(previous_mask)
        for command in value["finalize_restore"]:
            subprocess.run(command, check=True, capture_output=True)
        for entry in value["inventory"]:
            path = Path(value["target"]) / entry["path"]
            self.assertEqual(path.stat().st_mode & 0o7777, entry["mode"])
            if entry["kind"] == "file":
                self.assertEqual(cleanup.file_digest(path), (entry["size"], entry["sha256"]))
            else:
                self.assertTrue(path.is_dir())
        return value

    def test_archive_dry_run_has_no_writes(self):
        target = self.tree()
        before = sorted(self.root.rglob("*"))
        result = cleanup.execute(self.arguments("archive", target))
        self.assertEqual(result["status"], "dry-run")
        self.assertTrue(target.exists())
        self.assertEqual(before, sorted(self.root.rglob("*")))

    def test_archive_apply_and_restore(self):
        target = self.tree()
        target.chmod(0o750)
        (target / "nested").chmod(0o775)
        (target / "manifest.json").chmod(0o664)
        result = cleanup.execute(self.arguments("archive", target, "--apply"))
        self.assertTrue(result["removed"])
        self.assertFalse(target.exists())
        self.assertTrue(Path(result["archive"]).exists())
        marker = self.restore(result["restore_marker"])
        self.assertEqual(marker["prefix"], "build")
        self.assertTrue(Path(marker["manifests"][0]["copy"]).exists())

    def test_prune_prefix_and_no_prefix_restore(self):
        for index, prefix in enumerate(("", "snapshot")):
            with self.subTest(prefix=prefix):
                target = self.tree(f"validation/old-{index}/stage")
                archive = self.tar(target, prefix, extra=True)
                dry = cleanup.execute(self.arguments("prune", target, "--archive", str(archive),
                                                     "--prefix", prefix))
                self.assertEqual(dry["status"], "dry-run")
                result = cleanup.execute(self.arguments("prune", target, "--archive", str(archive),
                                                        "--prefix", prefix, "--apply"))
                self.assertFalse(target.exists())
                self.restore(result["restore_marker"])
                self.assertFalse((target / "captured").exists())

    def test_wrong_hash_retains_target(self):
        target = self.tree("validation/old/stage")
        archive = self.tar(target)
        (target / "nested" / "probe").write_bytes(b"same size wrong data!!!")
        with self.assertRaisesRegex(cleanup.Refusal, "mismatch"):
            cleanup.execute(self.arguments("prune", target, "--archive", str(archive), "--apply"))
        self.assertTrue(target.is_dir())
        reports = list(target.parent.glob("stage.cleanup-*.json"))
        self.assertEqual(json.loads(reports[0].read_text())["status"], "refused")

    def test_dot_prefix_refuses_before_deletion(self):
        target = self.tree("validation/old/stage")
        archive = self.tar(target, "./snapshot")
        with self.assertRaisesRegex(cleanup.Refusal, "must not start"):
            cleanup.execute(self.arguments("prune", target, "--archive", str(archive),
                                            "--prefix", "snapshot", "--apply"))
        self.assertTrue(target.exists())

    def test_concatenated_tar_restore_matches_verification(self):
        target = self.tree("validation/old/stage")
        first, second = io.BytesIO(), io.BytesIO()
        with tarfile.open(fileobj=first, mode="w") as stream:
            stream.add(target / "manifest.json", arcname="manifest.json")
        with tarfile.open(fileobj=second, mode="w") as stream:
            for path in sorted(target.rglob("*")):
                if path.name != "manifest.json":
                    stream.add(path, arcname=path.relative_to(target).as_posix(), recursive=False)
        archive = target.parent / "payload.tar.gz"
        archive.write_bytes(gzip.compress(first.getvalue() + second.getvalue()))
        result = cleanup.execute(self.arguments("prune", target, "--archive", str(archive),
                                                "--apply"))
        self.restore(result["restore_marker"])

    def test_file_only_archive_restores_empty_directories_and_modes(self):
        target = self.tree("validation/old/stage")
        (target / "empty" / "child").mkdir()
        (target / "nested").chmod(0o775)
        (target / "empty").chmod(0o775)
        archive = target.parent / "payload.tar.gz"
        with tarfile.open(archive, "w:gz") as stream:
            for path in sorted(target.rglob("*")):
                if path.is_file():
                    stream.add(path, arcname=path.relative_to(target).as_posix(), recursive=False)
        result = cleanup.execute(self.arguments("prune", target, "--archive", str(archive),
                                                "--apply"))
        self.assertEqual(result["verification"]["metadata_only_directories"], ["empty", "empty/child"])
        self.restore(result["restore_marker"])

    def test_wrong_mode_and_truncated_archive(self):
        target = self.tree("validation/old/stage")
        archive = self.tar(target)
        entries = cleanup.inspect_tree(target)
        (target / "nested" / "probe").chmod(0o644)
        with self.assertRaisesRegex(cleanup.Refusal, "permission mode"):
            cleanup.verify_archive(archive, cleanup.inspect_tree(target), "")
        data = archive.read_bytes()
        archive.write_bytes(data[:-6])
        with self.assertRaises((EOFError, OSError)):
            cleanup.verify_archive(archive, entries, "")
        self.assertTrue(target.exists())

    def test_scope_and_latest_protection(self):
        forbidden = ("dev/build", "prod/build", "validation/old/captured", "validation/old/tests",
                     "validation/old/source", "validation/wm-surface-summary-20261014/build",
                     "validation/wm-surface-units-5047651c496b-20261014T055652Z/stage",
                     "validation/wm-surface-native-5047651c496b-20261014T055900Z/build")
        for name in forbidden:
            target = self.root / name
            target.mkdir(parents=True)
            with self.subTest(name=name), self.assertRaises(cleanup.Refusal):
                cleanup.authorize(target, "prune" if target.name == "stage" else "archive")
        outside = Path(self.temporary.name) / "outside" / "build"
        outside.mkdir(parents=True)
        with self.assertRaises(cleanup.Refusal):
            cleanup.authorize(outside, "archive")

    def test_external_protection_and_invalid_configuration(self):
        target = self.tree()
        configuration = self.root / "cleanup-protected.json"
        configuration.write_text(json.dumps({"protected": ["validation/old-tooling"]}))
        with self.assertRaisesRegex(cleanup.Refusal, "Protected by"):
            cleanup.authorize(target, "archive")
        configuration.write_text('{"protected":"invalid"}')
        with self.assertRaisesRegex(cleanup.Refusal, "Invalid cleanup-protected"):
            cleanup.authorize(target, "archive")

    def test_symlink_and_hardlink_refusal(self):
        target = self.tree()
        (target / "link").symlink_to(target / "manifest.json")
        with self.assertRaisesRegex(cleanup.Refusal, "link"):
            cleanup.inspect_tree(target)
        (target / "link").unlink()
        os.link(target / "manifest.json", target / "hardlink")
        with self.assertRaisesRegex(cleanup.Refusal, "hardlink"):
            cleanup.inspect_tree(target)
        alias = self.root / "validation" / "alias"
        alias.symlink_to(target.parent, target_is_directory=True)
        with self.assertRaisesRegex(cleanup.Refusal, "Symlink"):
            cleanup.authorize(alias / "build", "archive")

    def test_duplicate_unsafe_and_archive_link_refusal(self):
        target = self.tree("validation/old/stage")
        entries = cleanup.inspect_tree(target)
        for names, link in ((("duplicate", "duplicate"), False), (("../unsafe",), False),
                            (("link",), True)):
            archive = target.parent / "bad.tar.gz"
            with tarfile.open(archive, "w:gz") as stream:
                for name in names:
                    member = tarfile.TarInfo(name)
                    if link:
                        member.type = tarfile.SYMTYPE
                        member.linkname = "/outside"
                    stream.addfile(member)
            with self.subTest(names=names), self.assertRaises(cleanup.Refusal):
                cleanup.verify_archive(archive, entries, "")

    def test_active_reference_or_incomplete_scan_refusal(self):
        target = self.tree()
        for scan in (([{"pid": 123, "path": str(target)}], []),
                     ([], [{"pid": 1, "error": "permission denied"}])):
            with patch.object(cleanup, "process_references", return_value=scan):
                with self.assertRaises(cleanup.Refusal):
                    cleanup.execute(self.arguments("archive", target, "--apply"))
            self.assertTrue(target.exists())

    def test_wrapper_arguments_skipped_but_real_ancestor_usage_checked(self):
        target = self.tree()
        proc = Path(self.temporary.name) / "proc"
        process = proc / "424242"
        (process / "fd").mkdir(parents=True)
        for name, value in (("cwd", "/"), ("root", "/"), ("exe", "/usr/bin/sudo")):
            (process / name).symlink_to(value)
        (process / "maps").write_text("")
        (process / "cmdline").write_bytes(b"sudo\0python3\0cleanup-wsl.py\0archive\0"
                                          + os.fsencode(target) + b"\0")
        with patch.object(cleanup, "ancestor_pids", return_value={424242}):
            self.assertEqual(REAL_PROCESS_REFERENCES(target, proc), ([], []))
            (process / "fd" / "5").symlink_to(target / "manifest.json")
            references, unreadable = REAL_PROCESS_REFERENCES(target, proc)
            self.assertEqual(len(references), 1)
            self.assertEqual(references[0]["kind"], "fd")
            self.assertEqual(unreadable, [])

    def test_shell_command_text_is_not_a_path_argument(self):
        target = self.tree()
        proc = Path(self.temporary.name) / "proc"
        process = proc / "424242"
        (process / "fd").mkdir(parents=True)
        for name, value in (("cwd", "/"), ("root", "/"), ("exe", "/bin/bash")):
            (process / name).symlink_to(value)
        (process / "maps").write_text("")
        (process / "cmdline").write_bytes(b"/bin/bash\0-lc\0"
                                          + os.fsencode(target / "nested" / "probe") + b" --arg x\0")
        with patch.object(cleanup, "ancestor_pids", return_value=set()):
            self.assertEqual(REAL_PROCESS_REFERENCES(target, proc), ([], []))
            (process / "cmdline").write_bytes(b"/bin/cat\0" + os.fsencode(target / "manifest.json")
                                              + b"\0")
            self.assertEqual(len(REAL_PROCESS_REFERENCES(target, proc)[0]), 1)


if __name__ == "__main__":
    unittest.main()
