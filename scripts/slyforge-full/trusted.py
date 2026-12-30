"""Read the current repository only. This process never runs downloaded code."""
import hashlib
import json
import os
from pathlib import Path
import re
import time
from urllib.parse import urlsplit
from urllib.request import build_opener, HTTPRedirectHandler, Request


REPO = "Mr-Shakos/SafeHouse"
API = "https://api.github.com/repos/" + REPO + "/actions/"
SHA = os.environ["GITHUB_SHA"]
BRANCH = os.environ["GITHUB_REF_NAME"]
ROOT = Path(os.environ["RUNNER_TEMP"]) / "workbench"
TOKEN = os.environ.pop("GH_READ")


def check(ok, message):
    if not ok:
        raise ValueError(message)


class SecureRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        check(urlsplit(newurl).scheme == "https", "Refusing an insecure redirect")
        target = super().redirect_request(req, fp, code, msg, headers, newurl)
        if target is not None:
            target.remove_header("Authorization")
        return target


def fetch(endpoint, destination=None, size=0):
    # Only the initial api.github.com request receives credentials. Never print
    # individual request URLs, response headers, tokens or signed redirects.
    request = Request(API + endpoint, headers={"Accept": "application/vnd.github+json",
                      "X-GitHub-Api-Version": "2022-11-28", "User-Agent": "SlyForge-Assembly"})
    request.add_unredirected_header("Authorization", "Bearer " + TOKEN)
    for attempt in range(3):
        try:
            with build_opener(SecureRedirect).open(request, timeout=120) as source:
                if destination is None:
                    return json.loads(source.read(8 * 1024**2))
                count = 0
                sha = hashlib.sha256()
                with destination.open("wb") as file:
                    while data := source.read(1024**2):
                        count += len(data)
                        check(count <= size, "Unexpected artifact size")
                        sha.update(data)
                        file.write(data)
                check(count == size, "Incomplete artifact")
                return "sha256:" + sha.hexdigest()
        except (OSError, EOFError) as error:
            if attempt == 2:
                raise RuntimeError(f"GitHub artifact API request failed ({getattr(error, 'code', 'transport')})") from None
            time.sleep(3 * (attempt + 1))


def successful(workflow, requested):
    if requested:
        check(re.fullmatch(r"[1-9][0-9]{0,18}", requested), "Enter a numeric Actions run ID")
        number = requested
    else:
        matches = fetch(f"workflows/{workflow}/runs?head_sha={SHA}&status=success&per_page=100")
        current = [r for r in matches["workflow_runs"] if r["head_branch"] == BRANCH and
                   r["event"] in ("push", "workflow_dispatch") and r["head_sha"] == SHA and
                   r.get("display_title") != "Assemble SlyForge Studio" and
                   r["head_repository"] and r["head_repository"]["full_name"] == REPO]
        check(current, f"Run {workflow} successfully on {BRANCH} at {SHA} before assembling.")
        number = str(max(r["id"] for r in current))
    run = fetch(f"runs/{number}")
    check(str(run["id"]) == number and run["status"] == "completed" and run["conclusion"] == "success"
          and run["event"] in ("push", "workflow_dispatch") and run["head_sha"] == SHA
          and run["head_branch"] == BRANCH and run["repository"]["full_name"] == REPO
          and run["head_repository"]["full_name"] == REPO and run["path"] == ".github/workflows/" + workflow,
          f"Rejected mismatched or untrusted run {number} for {workflow}")
    return run


def collect(workflow, requested, names):
    run = successful(workflow, requested)
    info = fetch(f"runs/{run['id']}/artifacts?per_page=100")
    check(info["total_count"] == len(info["artifacts"]), "Ambiguous artifact list")
    for local, name in names.items():
        matches = [a for a in info["artifacts"] if a["name"] == name]
        check(len(matches) == 1, f"Missing or ambiguous artifact {name}")
        artifact = matches[0]
        size = artifact["size_in_bytes"]
        check(not artifact["expired"] and 0 < size <= 768 * 1024**2 and
              artifact["created_at"] >= run["run_started_at"] and
              re.fullmatch(r"sha256:[0-9a-f]{64}", artifact.get("digest") or ""),
              f"Missing digest, expired, old attempt or oversized artifact: {name}")
        artifact_id = int(artifact["id"])
        actual = fetch(f"artifacts/{artifact_id}/zip", ROOT / (local + ".zip"), size)
        check(artifact["digest"] == actual, "GitHub digest mismatch for " + name)
        provenance[local] = {"workflow": workflow, "run": run["id"], "attempt": run["run_attempt"],
                             "artifact": artifact_id, "name": name, "digest": actual, "size": size}
        print(f"Verified {name} from run {run['id']}, {actual}", flush=True)


check(os.environ.get("GITHUB_ACTIONS") == "true" and os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
      and os.environ["GITHUB_REPOSITORY"] == REPO and os.environ["GITHUB_EVENT_NAME"] == "workflow_dispatch"
      and BRANCH in ("main", "feature/slyforge-studio-update") and os.environ["GITHUB_REF"] == "refs/heads/" + BRANCH
      and re.fullmatch(r"[0-9a-f]{40}", SHA), "Use the trusted Windows assembly workflow")
ROOT.mkdir()
provenance = {"repository": REPO, "commit": SHA, "branch": BRANCH}
collect("slyforge-workbench.yml", os.environ.get("WORKBENCH_RUN", ""),
        {"studio": "SlyForge-Studio-win-x64.zip", "portable": "SlyForge-Portable-win-x64.zip",
         "glsl": "SlyForge-GLSL-win-x64.zip"})
collect("slyforge-host.yml", os.environ.get("HOST_RUN", ""), {"host": "SlyForge-host-windows-x64-" + SHA})
(ROOT / "inputs.json").write_text(json.dumps(provenance, indent=2), encoding="utf-8")
