"""Для PlatformIO: дає прошивці версію з git, наприклад 2026-12-25-d07f5b9. Плюс наприкінці: є незакомічені зміни."""
import subprocess

Import("projenv")  # noqa: F821  лише наші файли, щоб ядро не збиралось заново після кожного коміту


def git(*words):
    return subprocess.run(["git", *words], cwd=projenv["PROJECT_DIR"], capture_output=True, text=True, check=True).stdout.strip()  # noqa: F821


try:
    version = git("log", "-1", "--format=%cs-%h")
    if git("status", "--porcelain", "--", "firmware/feeder_bench", "platformio.ini"):
        version += "+"
except (OSError, subprocess.CalledProcessError):
    version = "dev"  # немає git або репозиторію
projenv.Append(CPPDEFINES=[("FW_VERSION", projenv.StringifyMacro(version))])  # noqa: F821
print("Версія прошивки:", version)
