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
        self._unicode = None
        mapping = self.run("where", str(self.project / "Content/P4Check.uasset"))
        if len(mapping) != 1 or Path(mapping[0]["path"]).resolve().parent != self.project / "Content":
            raise ValueError("P4 工作区与当前项目路径不匹配")

    def _run_raw(self, *args, data=None, missing=False, timeout=90):
        result = subprocess.run(self.cmd + list(args), input=data or b"", capture_output=True,
                                cwd=self.project, timeout=timeout, creationflags=subprocess.CREATE_NO_WINDOW)
        stream = io.BytesIO(result.stdout)
        raw_records, records, errors = [], [], []
        absent = False
        while stream.tell() < len(result.stdout):
            raw = marshal.load(stream)
            row = {text(k): text(v) for k, v in raw.items()}
            if row.get("code") == "error":
                msg = row.get("data", "")
                if missing and row.get("generic") == "17" and (
                    "no such file" in msg or "not opened" in msg
                ):
                    absent = True
                else:
                    errors.append(msg)
            else:
                raw_records.append(raw)
                records.append(row)
        if errors or result.stderr or (result.returncode and not absent):
            details = "".join(errors) + text(result.stderr)
            if not details:
                details = "\n".join(r["data"] for r in records if r.get("data"))
            raise RuntimeError(details.strip() or f"P4 操作失败 (exit {result.returncode})")
        return raw_records, records

    def run(self, *args, data=None, missing=False, timeout=90):
        _, records = self._run_raw(*args, data=data, missing=missing, timeout=timeout)
        return records

    def is_unicode(self):
        if self._unicode is None:
            info = self.run("info")
            self._unicode = bool(info and info[0].get("unicode") == "enabled")
        return self._unicode

    def encode_p4(self, value):
        if self.is_unicode():
            return value.encode("utf-8")
        try:
            return value.encode("mbcs")
        except UnicodeEncodeError as exc:
            raise ValueError("文本包含当前 P4 服务器编码不支持的字符") from exc

    def changes(self):
        return {r["change"]: " ".join(r["desc"].split()) for r in self.run(
            "changes", "-s", "pending", "-c", self.workspace, "-u", self.user, "-l")}

    def create(self, desc):
        if not desc.strip() or any(c in desc for c in "\r\n\x00"):
            raise ValueError("请输入单行描述")
        spec = {b"Change": b"new", b"Client": self.encode_p4(self.workspace),
                b"User": self.encode_p4(self.user), b"Description": self.encode_p4(desc)}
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

    def opened_in_change(self, target):
        records = self.run("opened", "-c", target, missing=True)
        return [r for r in records if "depotFile" in r]

    def inspect_submit(self, target):
        if not target.isdecimal() or target not in self.changes():
            raise ValueError("请选择当前工作区的待提交变更单")
        spec_rows = self.run("change", "-o", target)
        if not spec_rows:
            raise RuntimeError(f"无法读取变更单 #{target} 的信息")
        description = spec_rows[0].get("Description", "").rstrip("\r\n")
        opened = self.opened_in_change(target)
        fstat_map = {}
        depot_paths = [r["depotFile"] for r in opened]
        for start in range(0, len(depot_paths), 48):
            batch = depot_paths[start:start + 48]
            for row in self.run("fstat", "-Ol", *batch, missing=True):
                if "depotFile" in row:
                    fstat_map[row["depotFile"]] = row
        rows = []
        for entry in opened:
            depot_file = entry["depotFile"]
            fs = fstat_map.get(depot_file, {})
            client_file = fs.get("clientFile", "")
            action = entry.get("action") or fs.get("action", "")
            file_type = entry.get("type") or fs.get("type", "")
            unresolved = "unresolved" in fs
            other_lock = fs.get("otherLock0", "")
            other_open = fs.get("otherOpen0", "")
            head_rev = fs.get("headRev", "")
            have_rev = fs.get("haveRev", "")
            out_of_date = bool(
                head_rev and have_rev and have_rev != head_rev
                and action not in ("add", "move/add", "branch")
            )
            missing_local = bool(
                client_file and action not in ("delete", "move/delete")
                and not Path(client_file).is_file()
            )
            rows.append(dict(
                depotFile=depot_file,
                clientFile=client_file,
                action=action,
                type=file_type,
                unresolved=unresolved,
                otherLock=other_lock,
                otherOpen=other_open,
                outOfDate=out_of_date,
                missingLocal=missing_local,
            ))
        return dict(
            workspace=self.workspace,
            target=target,
            description=description,
            files=rows,
        )

    def update_change_description(self, target, description):
        raw_rows, decoded_rows = self._run_raw("change", "-o", target)
        if not raw_rows:
            raise RuntimeError(f"无法读取变更单 #{target} 的表单")
        raw_spec = raw_rows[0]
        decoded = decoded_rows[0]
        if decoded.get("Change") != target or decoded.get("Status") != "pending":
            raise ValueError(f"变更单 #{target} 不处于待提交状态")
        new_desc = description.replace("\r\n", "\n").replace("\r", "\n").strip() + "\n"
        old_desc = decoded.get("Description", "").replace("\r\n", "\n").replace("\r", "\n").strip() + "\n"
        if new_desc == old_desc:
            return
        spec = {k: v for k, v in raw_spec.items() if k != b"code"}
        spec[b"Description"] = self.encode_p4(new_desc)
        self.run("change", "-i", data=marshal.dumps(spec, 0))

    def submit(self, target, description, expected_files, reopen=False, revert_unchanged=False):
        if not target.isdecimal() or target not in self.changes():
            raise ValueError("请选择当前工作区的待提交变更单")
        cleaned_desc = description.replace("\r\n", "\n").replace("\r", "\n").strip()
        if not cleaned_desc or "\x00" in cleaned_desc:
            raise ValueError("请填写变更单描述")
        if cleaned_desc.lower() in ("<enter description here>", "<saved by perforce>"):
            raise ValueError("请修改默认占位描述后再提交")
        current_opened = self.opened_in_change(target)
        current_depots = [r["depotFile"] for r in current_opened]
        if not current_depots:
            raise ValueError(f"变更单 #{target} 中没有待提交的文件")
        if sorted(current_depots) != sorted(expected_files):
            raise ValueError("变更单内的文件列表已发生变化，请重新打开提交窗口确认")

        self.update_change_description(target, cleaned_desc)

        args = ["submit"]
        if revert_unchanged and reopen:
            args.extend(["-f", "revertunchanged+reopen"])
        elif revert_unchanged:
            args.extend(["-f", "revertunchanged"])
        elif reopen:
            args.append("-r")
        args.extend(["-c", target])

        records = self.run(*args, timeout=300)
        submitted_change = ""
        messages = []
        for r in records:
            if r.get("submittedChange"):
                submitted_change = r["submittedChange"]
            data = r.get("data", "").strip()
            if data:
                messages.append(data)
                if not submitted_change:
                    m = re.search(r"renamed change (\d+) and submitted", data, re.IGNORECASE)
                    if not m:
                        m = re.search(r"Change (\d+) submitted", data, re.IGNORECASE)
                    if m:
                        submitted_change = m.group(1)
        return dict(
            submitted=True,
            originalChange=target,
            submittedChange=submitted_change or target,
            fileCount=len(current_depots),
            reopen=bool(reopen),
            revertUnchanged=bool(revert_unchanged),
            messages=messages,
        )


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
    action = request.get("action", "")
    target = request.get("target", "")
    if action == "inspect_submit":
        return client.inspect_submit(target)
    if action == "submit":
        return client.submit(
            target,
            request.get("description", ""),
            request.get("expected_files", []),
            reopen=bool(request.get("reopen", False)),
            revert_unchanged=bool(request.get("revert_unchanged", False)),
        )
    files = [Path(f) for f in request["files"]]
    for path in files:
        if (not path.resolve().is_relative_to(client.project) or path.suffix not in (".uasset", ".umap")
                or any(c in str(path) for c in "#@%*") or "..." in str(path)):
            raise ValueError("不支持的 P4 路径 " + str(path))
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
