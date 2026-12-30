"""Fail the release without printing credential values or user data."""
from pathlib import Path
import re
import subprocess
import sys

private_name = re.compile(
    r"(client_secret.*\.json|switch_newpipe_(google.*\.json|session\.json|auth\.txt))",
    re.IGNORECASE,
)
private_field = re.compile(rb'"(?:client_secret|refresh_token|cookie_header|access_token)"\s*:\s*"[^"]+"')


def check_payload(path):
    if private_field.search(path.read_bytes()):
        sys.exit("Release blocked: credential-shaped JSON found in a packaged file.")


def main():
    tracked = subprocess.check_output(["git", "ls-files", "-z"]).decode().split("\0")
    if any(private_name.fullmatch(Path(name).name) and Path(name).exists() for name in tracked):
        sys.exit("Release blocked: remove local account or OAuth files from version control.")
    for path in Path("resources").rglob("*"):
        if path.is_file():
            if private_name.fullmatch(path.name):
                sys.exit("Release blocked: private file in RomFS resources.")
            check_payload(path)
    for artifact in sys.argv[1:]:
        check_payload(Path(artifact))


if __name__ == "__main__":
    main()
