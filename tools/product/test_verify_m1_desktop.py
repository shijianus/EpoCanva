#!/usr/bin/env python3
"""Exercise desktop preflight in Windows PowerShell 5.1 without building a product."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import unittest


SCRIPT = "tools/product/verify_m1_desktop.ps1"
PREREQUISITES = (
    SCRIPT,
    "tools/ci/preserve_git_environment.py",
    "tools/product/build_product.ps1",
    "tools/product/build_identity.ps1",
    "tools/product/evidence_contract.ps1",
    "tools/product/test_inventory_contract.ps1",
)
RECORDS: list[dict] = []
DEFAULT_PYTHON = object()


def quote_ps(value: str | Path) -> str:
    return "'" + str(value).replace("'", "''") + "'"


def run(name: str, command: list[str], *, environment: dict | None = None) -> subprocess.CompletedProcess:
    completed = subprocess.run(command, cwd=ROOT, env=environment, capture_output=True,
                               encoding="utf-8", errors="replace", timeout=60, check=False)
    record = {"name": name, "command": command, "exit_code": completed.returncode,
              "stdout": completed.stdout, "stderr": completed.stderr}
    RECORDS.append(record)
    (EVIDENCE / "commands.json").write_text(json.dumps(RECORDS, indent=2) + "\n", encoding="utf-8")
    return completed


def ps(name: str, code: str) -> subprocess.CompletedProcess:
    preamble = "[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false); "
    return run(name, [str(SHELL), "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", preamble + code])


def snapshot_product() -> dict:
    build = ROOT / "build/m1-product"
    if not build.exists():
        return {"exists": False}
    # Record all file names and write metadata, and hash receipts/test evidence.
    files = {}
    for path in sorted(build.rglob("*")):
        if path.is_file():
            stat = path.stat()
            row = {"bytes": stat.st_size, "mtime_ns": stat.st_mtime_ns}
            if path.suffix.lower() in (".json", ".xml", ".log", ".txt"):
                row["sha256"] = hashlib.sha256(path.read_bytes()).hexdigest()
            files[path.relative_to(build).as_posix()] = row
    return {"exists": True, "files": files}


class DesktopPreflightTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.before = snapshot_product()
        (EVIDENCE / "product-before.json").write_text(json.dumps(cls.before, indent=2) + "\n", encoding="utf-8")
        cls.spaced = EVIDENCE / "Python With Spaces"
        created = run("create-space-path-venv-without-pip", [str(PYTHON), "-I", "-B", "-m", "venv",
                                                           "--without-pip", str(cls.spaced)])
        if created.returncode != 0:
            raise RuntimeError(created.stderr)
        cls.spaced_python = cls.spaced / "Scripts/python.exe"
        cls.alias = EVIDENCE / "WindowsApps/Python Alias"
        shutil.copytree(cls.spaced, cls.alias)
        cls.alias_python = cls.alias / "Scripts/python.exe"
        cls.invalid_exe = EVIDENCE / "invalid executable.exe"
        cls.invalid_exe.write_bytes(b"This is not a Windows executable.\n")
        discovery = ps("discover-python-applications", "@(Get-Command python.exe -CommandType Application -All | "
                       "ForEach-Object { $_.Source }) | ConvertTo-Json -Compress")
        if discovery.returncode != 0:
            raise RuntimeError(discovery.stderr)
        found = json.loads(discovery.stdout)
        cls.discovered = found if isinstance(found, list) else [found]
        cls.older_python = None
        for candidate in cls.discovered:
            if "windowsapps" in candidate.lower() or not Path(candidate).is_file():
                continue
            version = run("discover-python-version", [candidate, "-I", "-B", "-c",
                          "import json, sys; print(json.dumps(list(sys.version_info[:3])))"])
            if version.returncode == 0 and tuple(json.loads(version.stdout)) < (3, 14):
                cls.older_python = Path(candidate)
                break

    @classmethod
    def tearDownClass(cls) -> None:
        after = snapshot_product()
        unchanged = cls.before == after
        (EVIDENCE / "product-after.json").write_text(json.dumps(after, indent=2) + "\n", encoding="utf-8")
        (EVIDENCE / "product-unchanged.json").write_text(json.dumps({"unchanged": unchanged}) + "\n", encoding="utf-8")
        if not unchanged:
            raise AssertionError("Preflight changed the actual m1-product build directory or evidence")

    def invoke(self, *, python: Path | None | object = DEFAULT_PYTHON, root: Path | None = None,
               prefix: str = "", environment: dict | None = None) -> subprocess.CompletedProcess:
        if python is DEFAULT_PYTHON:
            python = PYTHON
        if root is None:
            root = ROOT
        if prefix:
            code = prefix + "\n& " + quote_ps(ROOT / SCRIPT) + " -RepoRoot " + quote_ps(root)
            if python is not None:
                code += " -PythonExe " + quote_ps(python)
            return ps(self.id(), code + " -PreflightOnly; exit $LASTEXITCODE")
        command = [str(SHELL), "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ROOT / SCRIPT),
                   "-RepoRoot", str(root)]
        if python is not None:
            command += ["-PythonExe", str(python)]
        return run(self.id(), command + ["-PreflightOnly"], environment=environment)

    def discovery(self, pythons: list[Path | str], shells: list[Path | str] | None = None) -> str:
        def entries(paths: list[Path | str]) -> str:
            return "; ".join("[pscustomobject]@{ Source = " + quote_ps(path) + " }" for path in paths)
        return ("function Get-Command { [CmdletBinding()] param([string]$Name, [string]$CommandType, [switch]$All) "
                "if ($Name -eq 'python.exe') { " + entries(pythons) + " } "
                "elseif ($Name -eq 'powershell.exe') { " + entries(shells if shells is not None else [SHELL]) + " } }")

    def passed(self, result: subprocess.CompletedProcess, python: Path | None = None) -> None:
        if python is None:
            python = PYTHON
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("DESKTOP PREFLIGHT PASS", result.stdout)
        self.assertIn("Python executable: " + str(python), result.stdout)
        self.assertIn("Python transport: child exit 0 and expected child exit 23 verified.", result.stdout)
        self.assertNotIn("When EpoCanva TSF focus test appears", result.stdout)

    def rejected(self, result: subprocess.CompletedProcess, text: str = "") -> None:
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertNotIn("DESKTOP PREFLIGHT PASS", result.stdout)
        if text:
            self.assertIn(text, " ".join((result.stdout + result.stderr).split()))

    def fixture(self, name: str) -> Path:
        root = EVIDENCE / name
        for relative in PREREQUISITES:
            target = root / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / relative, target)
        # Reaching the build branch creates a visible failure, without running a build.
        (root / "tools/product/build_product.ps1").write_text(
            "[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'UNEXPECTED_BUILD.txt'), 'called')\n"
            "throw 'Preflight reached the build entrypoint'\n", encoding="utf-8")
        return root

    def test_01_legacy_multi_path_failure_reproduces(self) -> None:
        paths = ", ".join(quote_ps(path) for path in [PYTHON, self.spaced_python, self.alias_python])
        result = ps(self.id(), "$python = @(" + paths + "); Write-Output $python.GetType().FullName; "
                    "try { & $python --version; exit 0 } catch { Write-Output $_.Exception.Message; exit 1 }")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("System.Object[]", result.stdout)
        self.assertIn(str(PYTHON), result.stdout)
        self.assertIn(str(self.spaced_python), result.stdout)

    def test_02_explicit_real_interpreter(self) -> None:
        self.passed(self.invoke())

    def test_03_default_actual_path(self) -> None:
        self.passed(self.invoke(python=None))

    def test_04_explicit_interpreter_with_spaces(self) -> None:
        self.passed(self.invoke(python=self.spaced_python), self.spaced_python)

    def test_05_default_selects_one_in_discovery_order(self) -> None:
        prefix = self.discovery([self.spaced_python, PYTHON, self.spaced_python])
        self.passed(self.invoke(python=None, prefix=prefix), self.spaced_python)

    def test_06_explicit_bypasses_python_discovery(self) -> None:
        self.passed(self.invoke(prefix=self.discovery([])))

    def test_07_missing_explicit_path_rejected_without_fallback(self) -> None:
        self.rejected(self.invoke(python=EVIDENCE / "missing python.exe"))

    def test_08_directory_rejected(self) -> None:
        self.rejected(self.invoke(python=EVIDENCE), "Expected an executable file")

    def test_09_existing_non_executable_file_rejected(self) -> None:
        self.rejected(self.invoke(python=self.invalid_exe))

    def test_10_nonzero_interpreter_probe_rejected(self) -> None:
        # This real executable rejects Python's flags; no fake exit code is injected.
        self.rejected(self.invoke(python=SHELL))

    def test_11_old_python_version_rejected(self) -> None:
        self.assertIsNotNone(self.older_python, "Version-rejection regression needs an installed older Python")
        self.rejected(self.invoke(python=self.older_python), "Expected Python 3.14")

    def test_12_default_skips_invalid_and_old_candidates(self) -> None:
        self.assertIsNotNone(self.older_python)
        prefix = self.discovery([self.invalid_exe, self.older_python, PYTHON])
        self.passed(self.invoke(python=None, prefix=prefix))

    def test_13_windowsapps_candidate_is_runnable_but_explicitly_rejected(self) -> None:
        runnable = run(self.id() + ".alias-control", [str(self.alias_python), "-I", "-B", "--version"])
        self.assertEqual(runnable.returncode, 0, runnable.stderr)
        self.rejected(self.invoke(python=self.alias_python), "Application execution aliases are not accepted")

    def test_14_default_skips_windowsapps_even_when_first(self) -> None:
        prefix = self.discovery([self.alias_python, PYTHON])
        self.passed(self.invoke(python=None, prefix=prefix))

    def test_15_alias_only_discovery_rejected(self) -> None:
        self.rejected(self.invoke(python=None, prefix=self.discovery([self.alias_python])), "No runnable Python")

    def test_16_empty_discovery_rejected(self) -> None:
        self.rejected(self.invoke(python=None, prefix=self.discovery([])), "No runnable Python")

    def test_17_multiple_powershell_paths_select_one_valid_path(self) -> None:
        prefix = self.discovery([PYTHON], [self.invalid_exe, PYTHON, SHELL, SHELL])
        result = self.invoke(python=None, prefix=prefix)
        self.passed(result)
        self.assertIn("PowerShell executable: " + str(SHELL), result.stdout)

    def test_18_missing_powershell_rejected(self) -> None:
        self.rejected(self.invoke(prefix=self.discovery([PYTHON], [])), "No runnable Windows PowerShell 5.1")

    def test_19_space_repo_and_build_receipt_tripwire(self) -> None:
        root = self.fixture("Repo With Spaces")
        self.passed(self.invoke(root=root, python=self.spaced_python), self.spaced_python)
        self.assertFalse((root / "build").exists(), "Preflight created a product build directory")
        self.assertFalse(list(root.rglob("UNEXPECTED_BUILD.txt")), "Preflight invoked the build")
        self.assertFalse(list(root.rglob("*receipt*.json")), "Preflight wrote a product receipt")

    def test_20_script_parse_errors_rejected(self) -> None:
        root = self.fixture("parse-error")
        (root / "tools/product/build_product.ps1").write_text("function Unclosed {\n", encoding="utf-8")
        self.rejected(self.invoke(root=root), "PowerShell parse failed")

    def test_21_missing_transport_rejected(self) -> None:
        root = self.fixture("missing-transport")
        (root / "tools/ci/preserve_git_environment.py").unlink()
        self.rejected(self.invoke(root=root), "Required script not found")

    def test_22_transport_real_failure_rejected(self) -> None:
        environment = dict(os.environ)
        environment["GIT_CONFIG_COUNT"] = "invalid-count"
        self.rejected(self.invoke(environment=environment))

    def test_23_transport_false_zero_without_child_rejected(self) -> None:
        root = self.fixture("false-zero-transport")
        (root / "tools/ci/preserve_git_environment.py").write_text("raise SystemExit(0)\n", encoding="utf-8")
        self.rejected(self.invoke(root=root), "Python transport child-process probe failed")

    def test_24_transport_losing_child_failure_code_rejected(self) -> None:
        root = self.fixture("lost-exit-transport")
        (root / "tools/ci/preserve_git_environment.py").write_text(
            "import sys\nif 'TRANSPORT_READY' in sys.argv[-1]:\n    print('EPOCANVA_M1_TRANSPORT_READY')\n"
            "raise SystemExit(0)\n", encoding="utf-8")
        self.rejected(self.invoke(root=root), "expected 23, got 0")

    def test_25_preflight_never_invokes_install_or_registration_commands(self) -> None:
        prefix = ("function Start-Process { throw 'INSTALL_OR_REGISTRATION_COMMAND' }; "
                  "function regsvr32.exe { throw 'INSTALL_OR_REGISTRATION_COMMAND' }; "
                  "function msiexec.exe { throw 'INSTALL_OR_REGISTRATION_COMMAND' }; "
                  "function reg.exe { throw 'INSTALL_OR_REGISTRATION_COMMAND' }; ")
        result = self.invoke(prefix=prefix)
        self.passed(result)
        self.assertNotIn("INSTALL_OR_REGISTRATION_COMMAND", result.stdout + result.stderr)

    def test_26_formal_build_focus_and_receipt_branch_preserved(self) -> None:
        original = run(self.id(), ["git", "-C", str(ROOT), "show", "HEAD:" + SCRIPT])
        self.assertEqual(original.returncode, 0, original.stderr)
        current = (ROOT / SCRIPT).read_text(encoding="utf-8")
        marker = "$previous = $env:EPOCANVA_TSF_FOCUS_WAIT_FOR_USER"
        self.assertEqual(current[current.index(marker):], original.stdout[original.stdout.index(marker):])
        self.assertIn("--repeat until-fail:9", current)
        self.assertIn("if ($receipt.status -cne 'verified')", current)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--python-exe", type=Path, default=Path(sys.executable))
    parser.add_argument("--evidence-dir", type=Path, required=True)
    args = parser.parse_args()
    ROOT = args.repo_root.resolve()
    PYTHON = args.python_exe.resolve()
    SHELL = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
    EVIDENCE = args.evidence_dir.resolve()
    EVIDENCE.relative_to(ROOT / "build/m1-desktop-preflight")
    EVIDENCE.mkdir(parents=True, exist_ok=False)
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(DesktopPreflightTests)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    summary = {"tests": result.testsRun, "failures": len(result.failures), "errors": len(result.errors),
               "skipped": len(result.skipped), "exit_code": 0 if result.wasSuccessful() else 1}
    (EVIDENCE / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    raise SystemExit(summary["exit_code"])
