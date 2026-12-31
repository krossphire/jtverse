#!/usr/bin/env python3
"""Create a draft GitHub release for a pushed tag. Never publishes a release."""
import hashlib
import json
import os
import subprocess
import sys
import urllib.parse
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from package_windows import ROOT, metadata, jtverse_readme


def main():
    env = os.environ
    if env.get("GITHUB_EVENT_NAME") != "push" or env.get("GITHUB_REF_TYPE") != "tag":
        raise SystemExit("Draft releases are only created by tag pushes")
    _, version, name = metadata()
    tag = env["GITHUB_REF_NAME"]
    repo = env["GITHUB_REPOSITORY"]
    token = env["GH_TOKEN"]
    api = env.get("GITHUB_API_URL", "https://api.github.com")
    uploads = env.get("GITHUB_UPLOAD_URL", "https://uploads.github.com")

    def request(method, url, data=None, content_type="application/json"):
        if isinstance(data, dict):
            data = json.dumps(data).encode("utf-8")
        req = urllib.request.Request(url, data=data, method=method, headers={
            "Authorization": f"Bearer {token}",
            "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28",
            "Content-Type": content_type,
            "User-Agent": "JTverse-release-workflow",
        })
        with urllib.request.urlopen(req, timeout=180) as r:
            body = r.read()
            return json.loads(body) if body else None

    def pages(path):
        result = []
        page = 1
        while True:
            batch = request("GET", f"{api}/repos/{repo}/{path}?per_page=100&page={page}")
            result.extend(batch)
            if len(batch) < 100:
                return result
            page += 1

    commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    if commit != env["GITHUB_SHA"]:
        raise SystemExit("Checked-out commit does not match the workflow commit")

    # Resolve lightweight and annotated tags to make sure the tag has not moved.
    obj = request("GET", f"{api}/repos/{repo}/git/ref/tags/{urllib.parse.quote(tag, safe='')}")["object"]
    while obj["type"] == "tag":
        obj = request("GET", f"{api}/repos/{repo}/git/tags/{obj['sha']}")["object"]
    if obj["sha"] != commit:
        raise SystemExit(f"Tag {tag} no longer points to the built commit")

    dist = Path(sys.argv[1] if len(sys.argv) > 1 else "release-dist")
    archive = dist / f"{name}.zip"
    sums = dist / "SHA256SUMS"
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if sums.read_text(encoding="ascii") != f"{digest}  {archive.name}\n":
        raise SystemExit("SHA256SUMS does not match the release zip")

    matches = [r for r in pages("releases") if r.get("tag_name") == tag]
    if any(not r["draft"] for r in matches):
        raise SystemExit(f"Release {tag} is already published; refusing to modify it")
    if len(matches) > 1:
        raise SystemExit(f"Multiple draft releases exist for {tag}")

    run_url = f"{env.get('GITHUB_SERVER_URL', 'https://github.com')}/{repo}/actions/runs/{env['GITHUB_RUN_ID']}"
    if matches:
        release = matches[0]
        print(f"Using existing draft release {release['id']} and keeping its notes")
    else:
        body = jtverse_readme(version)
        body += (f"\n## Build provenance\n\n"
                 f"- Tag: {tag}\n"
                 f"- Commit: {commit}\n"
                 f"- Workflow run: {run_url}\n"
                 f"- SHA-256 ({archive.name}): {digest}\n")
        release = request("POST", f"{api}/repos/{repo}/releases", {
            "tag_name": tag,
            "target_commitish": commit,
            "name": f"JTverse {version}",
            "body": body,
            "draft": True,
            "prerelease": "-" in version,
            "make_latest": "false",
        })
        if not release.get("draft"):
            raise SystemExit("GitHub did not return a draft release")

    rid = release["id"]

    def require_draft():
        current = request("GET", f"{api}/repos/{repo}/releases/{rid}")
        if not current.get("draft"):
            raise SystemExit("Release is no longer a draft; refusing to modify it")

    for path in (archive, sums):
        require_draft()
        for asset in pages(f"releases/{rid}/assets"):
            if asset["name"] == path.name:
                request("DELETE", f"{api}/repos/{repo}/releases/assets/{asset['id']}")
        query = urllib.parse.urlencode({"name": path.name})
        ctype = "application/zip" if path.suffix == ".zip" else "text/plain"
        uploaded = request("POST", f"{uploads}/repos/{repo}/releases/{rid}/assets?{query}",
                           path.read_bytes(), ctype)
        if uploaded.get("state") != "uploaded" or uploaded.get("size") != path.stat().st_size:
            raise SystemExit(f"Upload verification failed for {path.name}")
        print(f"Attached {path.name}")
    require_draft()
    print(f"Draft release ready for review: {release['html_url']}")


if __name__ == "__main__":
    main()
