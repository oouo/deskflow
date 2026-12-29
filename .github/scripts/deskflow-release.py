# SPDX-FileCopyrightText: (C) 2026 Deskflow contributors
# SPDX-License-Identifier: MIT
"""为个人 fork 准备、校验和发布来自同一提交的两个安装包."""

import hashlib
import json
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

FORK = "oouo/deskflow"
UPSTREAM = "deskflow/deskflow"
REMOTE = f"https://github.com/{UPSTREAM}.git"
BRANCH = "refs/heads/fix/image-clipboard"
BASE_FILE = ".github/deskflow-upstream"
WINDOWS = "Deskflow-Windows-x64.exe"
MAC = "Deskflow-macOS.dmg"


def run(*args: str, data: str | None = None) -> str:
    result = subprocess.run(args, input=data, capture_output=True, text=True, encoding="utf-8")
    if result.returncode:
        raise SystemExit(f"{args[0]} {args[1]} failed\n{result.stderr.strip()}\n{result.stdout.strip()}")
    return result.stdout.strip()


def version(tag: str) -> tuple[int, ...]:
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag):
        raise SystemExit(f"Unexpected stable release tag: {tag!r}")
    return tuple(map(int, tag[1:].split(".")))


def commit(value: str) -> str:
    if not re.fullmatch("[0-9a-f]{40}", value):
        raise SystemExit("Invalid commit ID")
    return value


def remote_ref(remote: str, ref: str) -> str:
    # 同时支持带注解和轻量标签. 标签对象必须解引用到实际提交.
    rows = run("git", "ls-remote", remote, ref, ref + "^{}")
    refs = {name: sha for sha, name in (line.split() for line in rows.splitlines())}
    return refs.get(ref + "^{}", refs.get(ref, ""))


def stable_release() -> tuple[str, str]:
    release = json.loads(run("gh", "api", f"repos/{UPSTREAM}/releases/latest"))
    tag = release["tag_name"]
    if release["draft"] or release["prerelease"]:
        raise SystemExit("Expected a published stable release")
    version(tag)
    return tag, commit(remote_ref(REMOTE, f"refs/tags/{tag}"))


def find_release(name: str) -> dict | None:
    # 按标签查找时 GitHub 会隐藏草稿, 列举仓库版本才能恢复上次中断的上传.
    pages = json.loads(run("gh", "api", f"repos/{FORK}/releases?per_page=100", "--paginate", "--slurp"))
    return next((r for page in pages for r in page if r["tag_name"] == name), None)


def output(**fields: str) -> None:
    with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as file:
        for key, value in fields.items():
            print(f"{key}={value}", file=file)


def candidate_ref(tag: str, head: str) -> str:
    return f"refs/heads/ci/deskflow-{tag}-{head[:12]}"


def merge_release(head: str, previous: str, tag: str, upstream: str) -> str:
    # 在 Git 对象库里三方合并, 不运行上游的脚本. 冲突退出时不改分支或标签.
    run("git", "fetch", "--no-tags", REMOTE, f"refs/tags/{tag}")
    if run("git", "rev-parse", "FETCH_HEAD^{commit}") != upstream:
        raise SystemExit("Upstream tag moved during fetch")
    run("git", "merge-base", "--is-ancestor", previous, upstream)
    # 相同的父提交产生相同的候选提交, 便于安全重试.
    date = run("git", "show", "-s", "--format=%cI", upstream)
    for role in ("AUTHOR", "COMMITTER"):
        os.environ[f"GIT_{role}_NAME"] = "github-actions[bot]"
        os.environ[f"GIT_{role}_EMAIL"] = "41898282+github-actions[bot]@users.noreply.github.com"
        os.environ[f"GIT_{role}_DATE"] = date
    # 先保留 fork 的发版入口和安装脚本, 避免上游连续修改同一工作流造成假冲突.
    # 临时提交只参与三方合并, 最终的两个父提交仍是 fork 和官方原始提交.
    run("git", "read-tree", upstream)
    run("git", "restore", "--staged", f"--source={head}", "--", ".github/workflows", ".github/scripts")
    filtered = commit(run("git", "commit-tree", run("git", "write-tree"), "-p", upstream,
                          "-m", "Keep fork workflows for merging"))
    tree = run("git", "merge-tree", "--write-tree", head, filtered).splitlines()[0]
    run("git", "read-tree", commit(tree))
    blob = run("git", "hash-object", "-w", "--stdin", data=f"{tag} {upstream}\n")
    run("git", "update-index", "--add", "--cacheinfo", f"100644,{blob},{BASE_FILE}")
    return commit(run("git", "commit-tree", run("git", "write-tree"), "-p", head, "-p", upstream,
                      "-m", f"chore: 同步 Deskflow {tag} 并保留剪贴板修复"))


def prepare(head: str, preview: bool) -> None:
    tag, upstream = stable_release()
    current, previous = run("git", "show", f"{head}:{BASE_FILE}").split()
    commit(previous)
    print(f"Upstream {tag} ({upstream}), fork base {current} ({previous})")
    if version(tag) < version(current) or (tag == current and previous != upstream):
        raise SystemExit("Upstream rollback or changed release tag. Review before merging.")
    name = f"oouo-{tag}"
    published = find_release(name)
    if published and not published["draft"]:
        # 同一稳定版已正式发布才能滚动清理. 已尝试但未发布的候选版本不能标记为无更新.
        if (not preview and tag == current and published.get("prerelease") is False
                and os.environ["GITHUB_EVENT_NAME"] == "schedule"):
            output(no_update="true")
        print(f"{name} already published. Nothing to build.")
        return
    if remote_ref("origin", BRANCH) != head:
        raise SystemExit("The fork has moved. Run from the latest default branch.")
    if run("git", "rev-parse", "--is-shallow-repository") == "true":
        run("git", "fetch", "--no-tags", "--unshallow", "origin", BRANCH)
    run("git", "merge-base", "--is-ancestor", previous, head)
    source = head
    if tag != current:
        source = merge_release(head, previous, tag, upstream)
        ref = candidate_ref(tag, head)
        existing = remote_ref("origin", ref)
        if existing and existing != source:
            raise SystemExit(f"Unexpected candidate at {ref}")
        if existing and os.environ["GITHUB_EVENT_NAME"] == "schedule":
            print(f"Already attempted {name}. Inspect the earlier run or retry stable manually.")
            return
        if not preview and not existing:
            run("git", "push", "origin", f"{source}:{ref}")
    print(f"Selected source {source} for {name}")
    if not preview:
        output(source=source, tag=tag, upstream=upstream)


def installers(run_id: str) -> dict[str, str]:
    if not run_id.isdecimal():
        raise SystemExit("Invalid run ID")
    endpoint = f"repos/{FORK}/actions"
    artifacts = json.loads(run("gh", "api", f"{endpoint}/runs/{run_id}/artifacts"))["artifacts"]
    if len(artifacts) != 2 or {a["name"] for a in artifacts} != {WINDOWS, MAC}:
        raise SystemExit("Expected exactly one Windows installer and one DMG from this run")
    hashes = {}
    for artifact in artifacts:
        name = artifact["name"]
        # archive:false 的单文件仍使用 GitHub 的 /zip 下载接口.
        with Path(name).open("xb") as file:
            subprocess.run(["gh", "api", f"{endpoint}/artifacts/{int(artifact['id'])}/zip"], stdout=file, check=True)
        data = Path(name).read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        if artifact["expired"] or len(data) != artifact["size_in_bytes"] or artifact["digest"] != "sha256:" + digest:
            raise SystemExit(f"Bad artifact checksum: {name}")
        if name == WINDOWS:
            offset = struct.unpack_from("<I", data, 60)[0]
            if data[:2] != b"MZ" or data[offset:offset + 6] != b"PE\0\0\x64\x86":
                raise SystemExit("Not an x64 Windows installer")
        elif data[-512:-508] != b"koly":
            raise SystemExit("Not a raw macOS disk image")
        hashes[name] = digest
    return hashes


def publish(head: str) -> None:
    tag, upstream = stable_release()
    if (tag, upstream) != (os.environ["UPSTREAM_TAG"], os.environ["UPSTREAM_SHA"]):
        raise SystemExit("A different upstream release became current during the build")
    source = commit(os.environ["SOURCE_SHA"])
    name = f"oouo-{tag}"
    release = find_release(name)
    if release and not release["draft"]:
        print(f"{name} already published")
        return
    marker = f"<!-- deskflow-fork {source} {upstream} -->"
    if release and marker not in (release["body"] or ""):
        raise SystemExit("A different draft already exists. Review it before publishing.")
    hashes = installers(os.environ["GITHUB_RUN_ID"])
    ref = candidate_ref(tag, head)
    tip = remote_ref("origin", BRANCH)
    if tip not in (head, source):
        raise SystemExit("New local changes detected. Refusing to move the fork.")
    if source != head:
        run("git", "fetch", "--no-tags", "origin", ref if tip == head else BRANCH)
        if run("git", "rev-parse", "FETCH_HEAD") != source or run("git", "rev-parse", f"{source}^1") != head:
            raise SystemExit("Candidate changed. Aborting promotion.")
    release_ref = f"refs/tags/{name}"
    previous = remote_ref("origin", release_ref)
    if previous and previous != source:
        raise SystemExit("Refusing to replace an existing tag")
    # 快进更新和标签创建同一事务完成. 分支有新提交时普通 push 会拒绝覆盖.
    run("git", "push", "--atomic", "origin", f"{source}:{BRANCH}", f"{source}:{release_ref}")
    notes = (
        f"{marker}\n基于 [Deskflow {tag}](https://github.com/{UPSTREAM}/releases/tag/{tag}) 的个人维护版。"
        "保留双向图片剪贴板和弱网下的键鼠优先处理。\n\n"
        "- Windows x64 请运行 EXE 安装程序。\n"
        "- macOS 14 及以上请打开 DMG，将 Deskflow 拖到应用程序。支持 Apple 芯片和 Intel，采用临时签名，未经 Apple 公证。\n\n"
        f"[本次构建](https://github.com/{FORK}/actions/runs/{os.environ['GITHUB_RUN_ID']}) · "
        f"[对应源码](https://github.com/{FORK}/tree/{source})\n\n"
        "| 安装包 | SHA-256 |\n| --- | --- |\n"
        + "".join(f"| {file} | {hashes[file]} |\n" for file in (WINDOWS, MAC))
    )
    if not release:
        run("gh", "release", "create", name, "--repo", FORK, "--verify-tag", "--draft",
            "--title", f"Deskflow {tag} · oouo", "--notes", notes)
    else:
        run("gh", "release", "edit", name, "--repo", FORK, "--notes", notes)
    run("gh", "release", "upload", name, WINDOWS, MAC, "--repo", FORK, "--clobber")
    draft = find_release(name)
    assets = draft["assets"] if draft and draft["draft"] else []
    if len(assets) != 2 or {a["name"]: a.get("digest") for a in assets} != {
        file: f"sha256:{digest}" for file, digest in hashes.items()
    }:
        raise SystemExit("Uploaded files failed verification. Release left in draft.")
    run("gh", "release", "edit", name, "--repo", FORK, "--draft=false", "--latest")
    print(f"Published https://github.com/{FORK}/releases/tag/{name}")
    if source != head and remote_ref("origin", ref) == source:
        run("git", "push", "origin", f":{ref}")


if __name__ == "__main__":
    if os.environ["GITHUB_REPOSITORY"] != FORK or os.environ["GITHUB_REF"] != BRANCH:
        raise SystemExit("Unexpected repository or branch")
    base = commit(os.environ["GITHUB_SHA"])
    if sys.argv[1] == "publish":
        publish(base)
    elif sys.argv[1] in ("stable", "check"):
        prepare(base, preview=sys.argv[1] == "check")
    else:
        raise SystemExit("Unsupported operation")
