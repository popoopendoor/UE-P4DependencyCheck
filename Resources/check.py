"""UE supplies the dependency graph. Only explicit UI operations can change P4."""
import configparser
import hashlib
import io
import json
import marshal
import os
from pathlib import Path
import re
import subprocess
import sys


def text(value):
    if isinstance(value, bytes):
        try:
            return value.decode("utf8")
        except UnicodeDecodeError:
            return value.decode("mbcs", "replace")
    return str(value)


class Client:
    def __init__(self, project):
        self.project = Path(project).resolve()
        ini = configparser.ConfigParser(interpolation=None)
        ini.read(self.project / "Saved/Config/WindowsEditor/SourceControlSettings.ini",
                 encoding="utf-8-sig")
        cfg = ini["PerforceSourceControl.PerforceSourceControlSettings"]
        self.workspace = cfg["Workspace"]
        self.user = cfg["UserName"]
        if not all((cfg["Port"], self.workspace, self.user)) or cfg.getboolean("UseP4Config", False):
            raise ValueError("请在 UE 的版本控制设置中指定服务器、用户和工作区")
        self.cmd = ["p4.exe", "-G", "-p", cfg["Port"], "-c", self.workspace, "-u", self.user]
        mapping = self.run("where", str(self.project / "Content/P4Check.uasset"))
        if len(mapping) != 1 or Path(mapping[0]["path"]).resolve().parent != self.project / "Content":
            raise ValueError("P4 工作区与当前项目路径不匹配")

    def run(self, *args, data=None, missing=False):
        result = subprocess.run(self.cmd + list(args), input=data or b"", capture_output=True,
                                cwd=self.project, timeout=90, creationflags=subprocess.CREATE_NO_WINDOW)
        stream = io.BytesIO(result.stdout)
        records, errors = [], []
        absent = False
        while stream.tell() < len(result.stdout):
            row = {text(k): text(v) for k, v in marshal.load(stream).items()}
            if row["code"] == "error":
                if missing and row.get("generic") == "17" and "no such file" in row["data"]:
                    absent = True
                else:
                    errors.append(row["data"])
            else:
                records.append(row)
        if errors or result.stderr or (result.returncode and not absent):
            details = "".join(errors) + text(result.stderr)
            if not details:
                details = "\n".join(r["data"] for r in records if r.get("data"))
            raise RuntimeError(details or f"P4 操作失败 (exit {result.returncode})")
        return records

    def changes(self):
        return {r["change"]: " ".join(r["desc"].split()) for r in self.run(
            "changes", "-s", "pending", "-c", self.workspace, "-u", self.user, "-l")}

    def create(self, desc):
        if not desc.strip() or any(c in desc for c in "\r\n\x00"):
            raise ValueError("请输入单行描述")
        spec = {b"Change": b"new", b"Client": self.workspace.encode("mbcs"),
                b"User": self.user.encode("mbcs"), b"Description": desc.encode("mbcs")}
        reply = self.run("change", "-i", data=marshal.dumps(spec, 0))
        return re.search(r"\b(\d+)\b", reply[0]["data"])[1]

    def status(self, files):
        result = {}
        for start in range(0, len(files), 48):
            batch = files[start:start + 48]
            rows = self.run("fstat", "-Ol", *map(str, batch), missing=True)
            found = {Path(r["clientFile"]): r for r in rows if "clientFile" in r}
            for path in batch:
                result[str(path)] = classify(path, found.get(path, {}), self.user)
        return result

    def apply(self, files, target, previous):
        if not target.isdecimal() or target not in self.changes():
            raise ValueError("请选择当前工作区的待提交变更单")
        current = self.status(files)
        for key, row in current.items():
            if row != previous[key] or not row["op"] or row["cl"] == target:
                raise ValueError("状态已变化或不允许操作，请重新检查 " + key)
        for action in ("add", "reopen"):
            paths = [p for p, row in current.items() if row["op"] == action]
            for i in range(0, len(paths), 48):
                self.run(action, "-c", target, *paths[i:i + 48])
        after = self.status(files)
        if any(r["cl"] != target for r in after.values()):
            raise RuntimeError("部分文件未移入，请重新检查")


def classify(path, r, user):
    action = r.get("action", "")
    cl = r.get("change", "")
    issues, op = [], ""
    exists = path.is_file()
    tracked = "headRev" in r and r.get("headAction") not in ("delete", "move/delete")
    if not exists:
        issues.append("本地缺失" if tracked else "引用丢失")
    if "otherOpen" in r or "otherLock" in r:
        issues.append("他人签出 " + r.get("otherOpen0", r.get("otherLock0", "")))
    if action and r.get("actionOwner", user) != user:
        issues.append("其他用户")
    if action and action not in ("edit", "add"):
        issues.append(action)
    if tracked and r.get("haveRev") != r["headRev"]:
        issues.append("版本落后" if "haveRev" in r else "未同步")
    if not issues:
        if action:
            op = "reopen"
        elif not tracked:
            issues.append("未入库")
            op = "add"
        elif "digest" in r and "binary" in r.get("headType", ""):
            with path.open("rb") as f:
                if hashlib.file_digest(f, "md5").hexdigest() != r["digest"].lower():
                    issues.append("本地修改未签出")
        else:
            issues.append("未校验摘要")
    return dict(issue=" · ".join(issues), op=op, cl=cl, action=action)


def execute(request):
    client = Client(request["project"])
    files = [Path(f) for f in request["files"]]
    for path in files:
        if (not path.resolve().is_relative_to(client.project) or path.suffix not in (".uasset", ".umap")
                or any(c in str(path) for c in "#@%*") or "..." in str(path)):
            raise ValueError("不支持的 P4 路径 " + str(path))
    target = request.get("target", "")
    if "create" in request:
        target = client.create(request["create"])
    if "previous" in request:
        client.apply(files, target, request["previous"])
        return {"done": True}
    return dict(workspace=client.workspace, changes=client.changes(), target=target,
                rows=client.status(files))


if __name__ == "__main__":
    try:
        response = execute(json.loads(Path(sys.argv[1]).read_text(encoding="utf-8-sig")))
    except Exception as exc:
        response = dict(error=str(exc) or type(exc).__name__)
    print(json.dumps(response, ensure_ascii=True))
