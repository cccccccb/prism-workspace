#!/usr/bin/env python3
"""Archive or prune explicitly selected WSL build copies; dry-run unless --apply.

Run apply with sufficient /proc visibility (normally sudo). No Pi access, glob
deletion, age-based selection, or source-tree traversal is performed.
"""

import argparse
from dataclasses import asdict, dataclass
from datetime import datetime, timezone
import fcntl
import gzip
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import sys
import tarfile
import uuid


BUILD_ROOT = Path("/home/ss/build/prism")
LATEST_SOURCE = "5047651c496b"
CHUNK = 1024 * 1024


class Refusal(RuntimeError):
    """A cleanup prerequisite was not established."""


@dataclass(frozen=True)
class Entry:
    path: str
    kind: str
    size: int
    sha256: str
    mode: int
    uid: int
    gid: int
    device: int
    inode: int
    mtime_ns: int
    ctime_ns: int


def digest(stream):
    result = hashlib.sha256()
    size = 0
    while block := stream.read(CHUNK):
        result.update(block)
        size += len(block)
    return size, result.hexdigest()


def file_digest(path):
    with path.open("rb") as stream:
        return digest(stream)


def absolute_path(value):
    path = Path(value)
    if not path.is_absolute() or ".." in path.parts:
        raise Refusal("Use an absolute path without '..'")
    return path


def reject_link_components(path):
    for part in (*reversed(path.parents), path):
        if part.is_symlink():
            raise Refusal(f"Symlink path component: {part}")


def protected(parts):
    return any(part in {"dev", "prod"} or part.startswith("wm-surface-summary")
               or (part.startswith("wm-surface-") and LATEST_SOURCE in part)
               for part in parts)


def extra_protection(path):
    configuration = BUILD_ROOT / "cleanup-protected.json"
    if not configuration.exists() and not configuration.is_symlink():
        return
    reject_link_components(configuration)
    try:
        value = json.loads(configuration.read_text())
        if not isinstance(value, dict) or not isinstance(value.get("protected"), list):
            raise ValueError("expected an object with a protected list")
        for item in value["protected"]:
            if not isinstance(item, str) or not item or ".." in Path(item).parts:
                raise ValueError("invalid protected path")
            retained = Path(item) if Path(item).is_absolute() else BUILD_ROOT / item
            if retained != BUILD_ROOT and BUILD_ROOT not in retained.parents:
                raise ValueError("protected path outside build root")
            if (path == retained or path in retained.parents or retained in path.parents):
                raise Refusal(f"Protected by cleanup-protected.json: {retained}")
    except (OSError, ValueError, TypeError) as error:
        raise Refusal(f"Invalid cleanup-protected.json: {error}") from error


def authorize(path, command):
    reject_link_components(path)
    try:
        parts = path.relative_to(BUILD_ROOT).parts
    except ValueError as error:
        raise Refusal("Path is outside the fixed WSL build root") from error

    if protected(parts):
        raise Refusal("Protected dev/prod/latest WM evidence path")
    extra_protection(path)
    validation = len(parts) == 3 and parts[0] == "validation"
    if command == "archive":
        allowed = (validation and parts[2] in {"build", "baseline-frozen", "install-stage"})
        allowed = allowed or parts == ("install-size-check",)
    else:
        allowed = (validation and parts[2] == "stage")
        allowed = allowed or (len(parts) == 3 and parts[0] == "bundles" and parts[2] == "root")
    if not allowed:
        raise Refusal("Path is not an explicitly allowed cleanup directory")
    if not path.is_dir() or path.is_mount():
        raise Refusal("Target must be an existing ordinary directory, not a mount")


def inspect_tree(root):
    entries = []
    root_device = root.stat().st_dev
    pending = [root]
    while pending:
        path = pending.pop()
        info = path.lstat()
        relative = path.relative_to(root).as_posix()
        if any(ord(char) < 32 for char in relative):
            raise Refusal(f"Control character in a path: {relative!r}")
        if info.st_dev != root_device or (path != root and path.is_mount()):
            raise Refusal(f"Nested filesystem/mount: {path}")
        if stat.S_ISDIR(info.st_mode):
            kind, size, sha256 = "directory", 0, ""
            pending.extend(sorted(path.iterdir(), reverse=True))
        elif stat.S_ISREG(info.st_mode) and info.st_nlink == 1:
            kind = "file"
            size, sha256 = file_digest(path)
            if stable_stat(info) != stable_stat(path.lstat()):
                raise Refusal(f"File changed while hashing: {path}")
        else:
            raise Refusal(f"Symlink, hardlink or special file: {path}")
        entries.append(Entry(relative, kind, size, sha256, stat.S_IMODE(info.st_mode),
                             info.st_uid, info.st_gid, info.st_dev, info.st_ino,
                             info.st_mtime_ns, info.st_ctime_ns))
    return sorted(entries, key=entry_path)


def stable_stat(info):
    return (info.st_dev, info.st_ino, info.st_size, info.st_mode, info.st_uid,
            info.st_gid, info.st_nlink, info.st_mtime_ns, info.st_ctime_ns)


def entry_path(entry):
    return entry.path


def inside(value, target):
    if not value.startswith("/"):
        return False
    path = Path(value.removesuffix(" (deleted)"))
    return path == target or target in path.parents


def ancestor_pids(proc_root):
    ancestors = set()
    pid = os.getpid()
    while pid and pid not in ancestors:
        ancestors.add(pid)
        try:
            status = (proc_root / str(pid) / "status").read_text().splitlines()
        except FileNotFoundError:
            break
        parent = next((line.split()[1] for line in status if line.startswith("PPid:")), "0")
        pid = int(parent)
    return ancestors


def process_references(target, proc_root=Path("/proc")):
    references, unreadable = [], []
    ancestors = ancestor_pids(proc_root)
    for process in proc_root.iterdir():
        if not process.name.isdigit() or int(process.name) == os.getpid():
            continue
        try:
            values = []
            for name in ("cwd", "exe", "root"):
                try:
                    values.append((name, os.readlink(process / name)))
                except FileNotFoundError:
                    pass
            for descriptor in (process / "fd").iterdir():
                try:
                    values.append(("fd", os.readlink(descriptor)))
                except FileNotFoundError:
                    pass
            for line in (process / "maps").read_text().splitlines():
                fields = line.split(None, 5)
                if len(fields) == 6:
                    values.append(("maps", fields[5]))

            cwd = next((value for kind, value in values if kind == "cwd"), "/")
            arguments = [] if int(process.name) in ancestors else (
                process / "cmdline").read_bytes().split(b"\0")
            executable = Path(os.fsdecode(arguments[0])).name if arguments else ""
            shell = executable in {"sh", "bash", "dash", "zsh", "ksh"}
            skip_command = False
            for argument in arguments:
                value = os.fsdecode(argument)
                if skip_command:
                    skip_command = False
                    continue
                if (shell and value.startswith("-") and not value.startswith("--") and "c" in value
                        or executable.startswith("python") and value == "-c"):
                    skip_command = True
                    continue
                if value.startswith("--") and "=" in value:
                    value = value.split("=", 1)[1]
                # Match independent path arguments, never a shell command string.
                if value.startswith("/"):
                    values.append(("argument", value))
                elif value and not value.startswith("-") and "/" in value:
                    values.append(("argument", os.path.normpath(os.path.join(cwd, value))))
            references.extend({"pid": int(process.name), "kind": kind, "path": value}
                              for kind, value in values if inside(value, target))
        except (FileNotFoundError, ProcessLookupError):
            continue
        except (PermissionError, OSError) as error:
            unreadable.append({"pid": int(process.name), "error": str(error)})
    return references, unreadable


def require_idle(path, report, apply):
    references, unreadable = process_references(path)
    report["active_references"] = references
    report["unreadable_processes"] = unreadable
    if references:
        raise Refusal("An active process references the target")
    if unreadable and apply:
        raise Refusal("Incomplete /proc visibility; use sudo for apply (same path protections)")


def member_path(value):
    if "\\" in value or any(ord(char) < 32 for char in value):
        raise Refusal(f"Unsafe archive member: {value!r}")
    path = PurePosixPath(value)
    if path.is_absolute() or ".." in path.parts:
        raise Refusal(f"Unsafe archive member: {value!r}")
    return "" if str(path) == "." else str(path)


def checked_archive_path(value, target):
    path = absolute_path(value)
    reject_link_components(path)
    if BUILD_ROOT not in path.parents or protected(path.relative_to(BUILD_ROOT).parts):
        raise Refusal("Archive must be a retained file under the WSL build root")
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or inside(str(path), target):
        raise Refusal("Archive must be an ordinary unlinked file outside the target")
    return path


def verify_archive(archive, entries, prefix):
    prefix = member_path(prefix)
    expected = {entry.path: entry for entry in entries}
    seen, found, directories, selected = set(), set(), {"."}, []
    with gzip.open(archive, "rb") as compressed:
        with tarfile.open(fileobj=compressed, mode="r|", ignore_zeros=True) as stream:
            for member in stream:
                name = member_path(member.name)
                if name in seen:
                    raise Refusal(f"Duplicate archive member: {name}")
                seen.add(name)
                if not member.isfile() and not member.isdir():
                    raise Refusal(f"Archive link or special member: {name}")
                relative = name
                included = not prefix or name == prefix or name.startswith(prefix + "/")
                if prefix and included and member.name.lstrip("/").startswith("./"):
                    raise Refusal("Prefixed archive members must not start with './'")
                if prefix and included:
                    relative = name[len(prefix):].lstrip("/")
                relative = relative or "."
                entry = expected.get(relative) if included else None
                if entry and stat.S_IMODE(member.mode) != entry.mode:
                    raise Refusal(f"Archive permission mode mismatch: {relative}")
                if member.isfile():
                    with stream.extractfile(member) as source:
                        size, sha256 = digest(source)
                    if entry:
                        if (entry.kind != "file" or size != entry.size
                                or sha256 != entry.sha256 or member.size != entry.size):
                            raise Refusal(f"Archive SHA256/size/type mismatch: {relative}")
                        found.add(relative)
                        selected.append(member.name)
                elif entry:
                    if entry.kind != "directory":
                        raise Refusal(f"Archive type mismatch: {relative}")
                    selected.append(member.name)
                    directories.add(relative)
                if included:
                    directories.update(str(parent) for parent in PurePosixPath(relative).parents)
            # Read through the gzip trailer, including CRC, rather than stopping at tar zeros.
            while compressed.read(CHUNK):
                pass
    missing = [entry.path for entry in entries if entry.kind == "file" and entry.path not in found]
    if missing:
        raise Refusal(f"Archive does not cover target entries: {missing[:12]}")
    metadata_directories = [entry.path for entry in entries
                            if entry.kind == "directory" and entry.path not in directories]
    for directory in metadata_directories:
        if any(entry.kind == "file" and PurePosixPath(directory) in PurePosixPath(entry.path).parents
               for entry in entries):
            raise Refusal(f"Uncovered directory is not empty: {directory}")
    return {"sha256": file_digest(archive)[1], "prefix": prefix,
            "verified_files": len(found), "restore_members": selected,
            "metadata_only_directories": metadata_directories,
            "archive_members": len(seen)}


def sync_parent(path):
    descriptor = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(descriptor)
    finally:
        os.close(descriptor)


def atomic_json(path, value, owner):
    temporary = path.with_name(path.name + ".tmp")
    with temporary.open("x", encoding="utf-8") as stream:
        json.dump(value, stream, indent=2, sort_keys=True)
        stream.write("\n")
        stream.flush()
        os.fsync(stream.fileno())
    os.chown(temporary, *owner)
    os.replace(temporary, path)
    sync_parent(path.parent)


def ordinary_tar_member(member):
    if not member.isfile() and not member.isdir():
        raise Refusal(f"Source became a link/special file: {member.name}")
    return member


def make_archive(target, destination, entries, owner):
    needed = sum(entry.size for entry in entries) + CHUNK
    if shutil.disk_usage(target.parent).free < needed:
        raise Refusal("Insufficient free space for a worst-case lossless archive")
    temporary = destination.with_name(destination.name + ".tmp")
    try:
        with temporary.open("xb") as raw:
            with gzip.GzipFile(fileobj=raw, mode="wb", compresslevel=1, mtime=0) as compressed:
                with tarfile.open(fileobj=compressed, mode="w|", format=tarfile.PAX_FORMAT) as archive:
                    for entry in entries:
                        source = target if entry.path == "." else target / entry.path
                        name = target.name if entry.path == "." else target.name + "/" + entry.path
                        archive.add(source, arcname=name, recursive=False, filter=ordinary_tar_member)
            raw.flush()
            os.fsync(raw.fileno())
        verification = verify_archive(temporary, entries, target.name)
        os.chown(temporary, *owner)
        os.replace(temporary, destination)
        sync_parent(destination.parent)
        return verification
    finally:
        if temporary.exists():
            temporary.unlink()


def write_recovery(target, archive, entries, verification, stamp, owner):
    marker = target.parent / f"{target.name}.restore-{stamp}.json"
    members = target.parent / f"{target.name}.restore-{stamp}.members"
    with members.open("x", encoding="utf-8") as stream:
        stream.write("\n".join(verification["restore_members"]) + "\n")
        stream.flush()
        os.fsync(stream.fileno())
    os.chown(members, *owner)

    manifests = []
    for entry in entries:
        if entry.kind == "file" and Path(entry.path).name in {"manifest.json", "snapshot.json"}:
            copy = target.parent / f"{target.name}.manifest-{stamp}-{len(manifests)}.json"
            shutil.copyfile(target / entry.path, copy)
            os.chown(copy, *owner)
            with copy.open("rb") as stream:
                os.fsync(stream.fileno())
            manifests.append({"source": entry.path, "copy": str(copy), "sha256": entry.sha256})

    prefix = verification["prefix"]
    restore = ["tar", "--ignore-zeros", "--same-permissions", "--no-recursion", "--verbatim-files-from", "--no-unquote", "-xzf",
               str(archive), "-C", str(target), "--files-from", str(members)]
    if prefix:
        restore.extend(["--strip-components", str(len(PurePosixPath(prefix).parts))])
    directories = [entry for entry in entries if entry.kind == "directory"]
    prepare_directories = [["mkdir", "-p", "--", str(target / entry.path)]
                           for entry in directories if entry.path != "."]
    finalize = []
    for entry in sorted(directories, key=directory_depth, reverse=True):
        destination = str(target / entry.path)
        finalize.extend([["chown", f"{entry.uid}:{entry.gid}", destination],
                         ["chmod", format(entry.mode, "o"), destination]])
    atomic_json(marker, {"target": str(target), "archive": str(archive),
                        "archive_sha256": verification["sha256"], "prefix": prefix,
                        "prepare_restore": ["mkdir", "-p", str(target)],
                        "prepare_directories": prepare_directories,
                        "restore_command": restore,
                        "finalize_restore": finalize,
                        "manifests": manifests,
                        "inventory": [asdict(entry) for entry in entries]}, owner)
    return str(marker)


def directory_depth(entry):
    return len(PurePosixPath(entry.path).parts)


def execute(args):
    target = absolute_path(args.path)
    authorize(target, args.command)
    owner = (target.stat().st_uid, target.stat().st_gid)
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + "-" + uuid.uuid4().hex[:8]
    report_path = target.parent / f"{target.name}.cleanup-{stamp}.json"
    report = {"command": args.command, "target": str(target), "apply": args.apply,
              "status": "checking", "removed": False}
    lock = None
    try:
        if args.apply:
            lock_path = target.parent / f".{target.name}.cleanup.lock"
            reject_link_components(lock_path)
            lock = lock_path.open("a")
            if os.fstat(lock.fileno()).st_nlink != 1:
                raise Refusal("Cleanup lock is hardlinked")
            os.chown(lock_path, *owner)
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        require_idle(target, report, args.apply)
        entries = inspect_tree(target)
        report["inventory"] = [asdict(entry) for entry in entries]
        report["file_bytes"] = sum(entry.size for entry in entries)

        if args.command == "archive":
            archive = target.parent / f"{target.name}.cleanup-{stamp}.tar.gz"
            report["archive"] = str(archive)
            if not args.apply:
                report["status"] = "dry-run"
                return report
            verification = make_archive(target, archive, entries, owner)
        else:
            archive = checked_archive_path(args.archive, target)
            before = archive.stat()
            verification = verify_archive(archive, entries, args.prefix)
            if stable_stat(archive.stat()) != stable_stat(before):
                raise Refusal("Retained archive changed during verification")
        report["archive"] = str(archive)
        report["verification"] = verification
        if not args.apply:
            report["status"] = "dry-run"
            return report

        report["restore_marker"] = write_recovery(target, archive, entries, verification, stamp, owner)
        authorize(target, args.command)
        require_idle(target, report, True)
        if inspect_tree(target) != entries:
            raise Refusal("Source changed after archive verification; source retained")
        if file_digest(archive)[1] != verification["sha256"]:
            raise Refusal("Archive changed before cleanup; source retained")
        report["status"] = "verified-before-removal"
        atomic_json(report_path, report, owner)

        shutil.rmtree(target)
        sync_parent(target.parent)
        report["removed"] = True
        report["status"] = "complete"
        return report
    except Exception as error:
        report["status"] = "refused"
        report["error"] = str(error)
        error.cleanup_report = report
        raise
    finally:
        if args.apply:
            atomic_json(report_path, report, owner)
        if lock:
            lock.close()


def parser():
    result = argparse.ArgumentParser(description=__doc__)
    commands = result.add_subparsers(dest="command", required=True)
    for command in ("archive", "prune"):
        sub = commands.add_parser(command)
        sub.add_argument("path", help="Absolute allowlisted expanded directory")
        sub.add_argument("--apply", action="store_true", help="Apply after complete verification")
        if command == "prune":
            sub.add_argument("--archive", required=True, help="Retained gzip tar archive")
            sub.add_argument("--prefix", default="", help="Archive member prefix mapping to PATH")
    return result


def main():
    args = parser().parse_args()
    try:
        report = execute(args)
    except (OSError, RuntimeError, ValueError, tarfile.TarError, EOFError) as error:
        print(json.dumps(getattr(error, "cleanup_report",
                                 {"status": "refused", "error": str(error), "removed": False}),
                         indent=2, sort_keys=True))
        return 1
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
