"""Getting a program from the internet: the C compiler, on Windows (native64.py).

What's downloaded has to match a pinned checksum before it's unpacked, into a folder of its own in paths.TOOLS."""

import hashlib
import os
import shutil
import tarfile
import tempfile
import urllib.request
import zipfile
from typing import Callable, Optional

from . import paths


class FetchError(Exception):
    """What went wrong, in plain words."""


def download(url: str, checksum: str, dest: str) -> None:
    """checksum: SHA-256, in hex."""
    req = urllib.request.Request(url, headers={"User-Agent": "SparkPlay"})
    h = hashlib.sha256()
    try:
        with urllib.request.urlopen(req, timeout=60) as r, open(dest, "wb") as out:
            while chunk := r.read(1 << 16):
                out.write(chunk)
                h.update(chunk)
    except OSError as e:
        raise FetchError(f"The download failed: {e}") from e
    if h.hexdigest() != checksum:
        raise FetchError("The download doesn't match the expected file (checksum differs), "
                         "so Spark Play didn't use it.")


def safe_rel(name: str) -> Optional[str]:
    """A member path that stays inside the folder, with / separators, or None."""
    name = name.replace("\\", "/")
    parts = [p for p in name.split("/") if p not in ("", ".")]
    if not parts or name.startswith("/") or any(p == ".." for p in parts) or ":" in parts[0]:
        return None
    return "/".join(parts)


def _write(root: str, rel: str, data: bytes, executable: bool) -> None:
    path = os.path.join(root, *rel.split("/"))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as fh:
        fh.write(data)
    if not paths.WINDOWS:
        os.chmod(path, 0o755 if executable else 0o644)


def program(what: str, folder: str, url: str, checksum: str,
            skip: Callable[[str], bool] = lambda rel: False) -> None:
    """A .zip or .tar.gz, unpacked into TOOLS/folder. Raises FetchError."""
    os.makedirs(paths.TOOLS, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix=".fetch-", dir=paths.TOOLS)
    try:
        archive = os.path.join(tmp, "download")
        download(url, checksum, archive)
        dest = os.path.join(tmp, "unpacked")
        os.makedirs(dest)
        if url.endswith(".zip"):
            with zipfile.ZipFile(archive) as z:
                for info in z.infolist():
                    rel = safe_rel(info.filename)
                    if rel and not info.is_dir() and not skip(rel):
                        _write(dest, rel, z.read(info), False)
        else:
            with tarfile.open(archive, "r:gz") as tar:
                for m in tar:
                    rel = safe_rel(m.name)
                    if rel and m.isfile() and not skip(rel):
                        _write(dest, rel, tar.extractfile(m).read(), bool(m.mode & 0o100))
        final = os.path.join(paths.TOOLS, folder)
        if os.path.exists(final):
            shutil.rmtree(final)
        os.replace(dest, final)
    except (OSError, tarfile.TarError, zipfile.BadZipFile) as e:
        raise FetchError(f"Couldn't unpack {what}: {e}") from e
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
