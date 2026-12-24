"""ChemStation AI v7.2 - Operations Center (module van hanh 24/7).

Module doc lap, khong import gcs_web_server de tranh vong lap import. Cung cap:

  1. AuditLog       : nhat ky bat bien (append-only JSONL) cho moi thao tac ghi.
  2. BackupManager  : sao luu dinh ky SQLite + cau hinh, tai ve, phuc hoi an toan.
  3. MetricsRegistry: bo dem/gauge xuat dinh dang Prometheus (text/plain 0.0.4).
  4. build_daily_digest / format_uptime: bao cao van hanh ngay dang van ban.

Nguyen tac du lieu: khong bao gio bia so lieu. Gia tri thieu phai hien "—".
"""

from __future__ import annotations

import collections
import datetime as _dt
import io
import json
import math
import os
import re
import sqlite3
import tempfile
import threading
import time
import zipfile

OPS_VERSION = "7.2"

DEFAULT_AUDIT_MAX_BYTES = 4 * 1024 * 1024
DEFAULT_AUDIT_KEEP = 3
DEFAULT_BACKUP_KEEP = 7
BACKUP_PREFIX = "gcs_backup_"
DB_ARCNAME = "db/usv_cloud_telemetry.db"
MANIFEST_ARCNAME = "manifest.json"

_MAX_AUDIT_DETAIL_BYTES = 2000
_MAX_AUDIT_TAIL = 2000
_SAFE_NAME_RE = re.compile(r"^[A-Za-z0-9._-]{1,64}$")
_ALLOWED_RESTORE_PREFIXES = ("configs/", "data/")
_METRIC_NAME_RE = re.compile(r"[^A-Za-z0-9_:]")
_METRIC_LABEL_RE = re.compile(r"[^A-Za-z0-9_]")
# Khoa nhay cam: bi loai bo khoi ban sao luu va duoc giu lai khi phuc hoi.
_SECRET_KEY_RE = re.compile(r"(token|pass|passwd|secret|api_?key|webhook)", re.IGNORECASE)
_SECRET_KEY_EXTRA = frozenset({"discord", "discord_webhook", "webhook_url", "discord_url"})
_SECRET_VALUE_RES = (
    re.compile(r"discord(?:app)?\.com/api/webhooks/", re.IGNORECASE),
    re.compile(r"hooks\.slack\.com/services/", re.IGNORECASE),
    re.compile(r"\bxox[baprs]-[A-Za-z0-9-]{10,}"),
)


def _is_secret_key(key) -> bool:
    k = str(key)
    return bool(_SECRET_KEY_RE.search(k)) or k.strip().lower() in _SECRET_KEY_EXTRA


def _is_secret_value(val) -> bool:
    if not isinstance(val, str) or not val:
        return False
    return any(rx.search(val) for rx in _SECRET_VALUE_RES)


def redact_secrets(obj, depth: int = 0):
    """Sao chep dict/list va thay gia tri cac khoa nhay cam bang chuoi rong."""
    if depth > 8:
        return obj
    if isinstance(obj, dict):
        out = {}
        for key, val in obj.items():
            if _is_secret_key(key):
                out[key] = ""
            else:
                out[key] = redact_secrets(val, depth + 1)
        return out
    if isinstance(obj, list):
        return [redact_secrets(v, depth + 1) for v in obj]
    if _is_secret_value(obj):
        return ""
    return obj


def merge_preserve_secrets(incoming, existing, depth: int = 0):
    """Gop du lieu phuc hoi voi du lieu hien tai, giu lai bi mat dang co."""
    if depth > 8 or not isinstance(incoming, dict) or not isinstance(existing, dict):
        return incoming
    merged = dict(incoming)
    for key, old_val in existing.items():
        if _is_secret_key(key) and not merged.get(key):
            merged[key] = old_val
        elif isinstance(old_val, dict) and isinstance(merged.get(key), dict):
            merged[key] = merge_preserve_secrets(merged[key], old_val, depth + 1)
    return merged


def _utc_iso(timespec: str = "seconds") -> str:
    return _dt.datetime.now(_dt.timezone.utc).isoformat(timespec=timespec)


# ============================================================================
# 1) Append-only audit log
# ============================================================================
class AuditLog:
    """Nhat ky bat bien dang JSONL, tu xoay vong theo dung luong.

    Moi dong la mot JSON doc lap. Khong bao gio ghi token / mat khau: phia goi
    phai truyen `actor` da duoc che (vi du "token:ab12****").
    """

    def __init__(self, path: str, max_bytes: int = DEFAULT_AUDIT_MAX_BYTES, keep: int = DEFAULT_AUDIT_KEEP):
        self.path = os.path.abspath(str(path))
        self.max_bytes = max(64 * 1024, int(max_bytes))
        self.keep = max(1, int(keep))
        self._lock = threading.Lock()
        self._writes = 0
        try:
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
        except OSError:
            pass

    # -- internal -------------------------------------------------------
    def _rotate_locked(self, incoming_bytes: int) -> None:
        try:
            size = os.path.getsize(self.path)
        except OSError:
            return
        if (size + incoming_bytes) <= self.max_bytes:
            return
        if self.keep <= 1:
            try:
                os.remove(self.path)
            except OSError:
                pass
            return
        oldest = f"{self.path}.{self.keep - 1}"
        if os.path.exists(oldest):
            try:
                os.remove(oldest)
            except OSError:
                pass
        for idx in range(self.keep - 2, 0, -1):
            src = f"{self.path}.{idx}"
            if os.path.exists(src):
                try:
                    os.replace(src, f"{self.path}.{idx + 1}")
                except OSError:
                    pass
        try:
            os.replace(self.path, f"{self.path}.1")
        except OSError:
            try:
                os.remove(self.path)
            except OSError:
                pass

    # -- public ---------------------------------------------------------
    def write(self, action: str, actor: str = "system", ip: str = "", ok: bool = True,
              detail=None, **fields) -> dict:
        """Ghi mot ban ghi audit va tra ve dict da ghi."""
        detail_obj = dict(detail) if isinstance(detail, dict) else {}
        for k, v in fields.items():
            if v is not None:
                detail_obj[str(k)[:32]] = v
        if detail_obj:
            try:
                raw = json.dumps(detail_obj, ensure_ascii=False, default=str)
            except (TypeError, ValueError):
                raw = str(detail_obj)
            raw_bytes = raw.encode("utf-8")
            if len(raw_bytes) > _MAX_AUDIT_DETAIL_BYTES:
                detail_obj = {
                    "_truncated": True,
                    "raw": raw_bytes[:_MAX_AUDIT_DETAIL_BYTES].decode("utf-8", "ignore"),
                }
        rec = {
            "ts": _utc_iso(),
            "epoch": round(time.time(), 3),
            "action": (str(action or "unknown").strip()[:64] or "unknown"),
            "actor": (str(actor or "system").strip()[:48] or "system"),
            "ip": str(ip or "")[:45],
            "ok": bool(ok),
            "detail": detail_obj,
        }
        line = json.dumps(rec, ensure_ascii=False, default=str) + "\n"
        line_bytes = len(line.encode("utf-8"))
        with self._lock:
            self._rotate_locked(line_bytes)
            try:
                with open(self.path, "a", encoding="utf-8") as fh:
                    fh.write(line)
                    fh.flush()
                self._writes += 1
            except OSError:
                pass
        return rec

    def tail(self, limit: int = 100) -> list:
        """Tra ve `limit` ban ghi moi nhat (moi nhat truoc)."""
        try:
            lim = int(limit)
        except (TypeError, ValueError):
            lim = 100
        lim = max(1, min(lim, _MAX_AUDIT_TAIL))
        buf = collections.deque(maxlen=lim)
        try:
            with open(self.path, "r", encoding="utf-8", errors="replace") as fh:
                for line in fh:
                    line = line.strip()
                    if not line:
                        continue
                    try:
                        buf.append(json.loads(line))
                    except ValueError:
                        continue
        except OSError:
            return []
        return list(buf)[::-1]

    def stats(self) -> dict:
        size_b, entries = 0, 0
        try:
            size_b = os.path.getsize(self.path)
        except OSError:
            size_b = 0
        try:
            with open(self.path, "r", encoding="utf-8", errors="replace") as fh:
                for line in fh:
                    if line.strip():
                        entries += 1
        except OSError:
            entries = 0
        rotated = sum(1 for i in range(1, self.keep) if os.path.exists(f"{self.path}.{i}"))
        return {
            "path": self.path,
            "size_kb": round(size_b / 1024.0, 1),
            "entries": entries,
            "rotated_files": rotated,
            "max_bytes": self.max_bytes,
            "keep": self.keep,
            "writes_session": self._writes,
        }


# ============================================================================
# 2) Backup manager
# ============================================================================
class BackupManager:
    """Sao luu / phuc hoi SQLite + cau hinh JSON.

    - `create()` dung sqlite3 backup API nen ban sao luu luon nhat quan ke ca khi
      server dang ghi.
    - `restore()` chan path traversal, chi chap nhan *.json trong configs/ hoac
      data/ va mot file DB duy nhat; luon tao ban sao luu truoc khi ghi de.
    """

    def __init__(self, backup_dir: str, configs_dir: str = None, data_dir: str = None,
                 db_path_fn=None, extra_files_fn=None, db_restore_fn=None,
                 keep: int = DEFAULT_BACKUP_KEEP, prefix: str = BACKUP_PREFIX):
        self.backup_dir = os.path.abspath(str(backup_dir))
        self.configs_dir = os.path.abspath(str(configs_dir)) if configs_dir else os.path.dirname(self.backup_dir)
        self.data_dir = os.path.abspath(str(data_dir)) if data_dir else os.path.join(self.configs_dir, "data")
        self.db_path_fn = db_path_fn
        self.extra_files_fn = extra_files_fn
        self.db_restore_fn = db_restore_fn
        self.keep = max(1, int(keep))
        self.prefix = str(prefix or BACKUP_PREFIX)
        self._lock = threading.Lock()
        try:
            os.makedirs(self.backup_dir, exist_ok=True)
        except OSError:
            pass

    # -- helpers --------------------------------------------------------
    def _current_db_path(self) -> str:
        if callable(self.db_path_fn):
            try:
                return str(self.db_path_fn() or "")
            except Exception:
                return ""
        return ""

    def _extra_files(self) -> list:
        if not callable(self.extra_files_fn):
            return []
        try:
            raw = self.extra_files_fn() or []
        except Exception:
            return []
        out = []
        for item in raw:
            try:
                p = os.path.abspath(str(item))
            except (TypeError, ValueError):
                continue
            if os.path.isfile(p) and _SAFE_NAME_RE.match(os.path.basename(p)):
                out.append(p)
        return out

    def _arcname_for(self, path: str) -> str:
        base = os.path.basename(path)
        parent = os.path.dirname(path)
        if os.path.normcase(parent) == os.path.normcase(self.data_dir):
            return f"data/{base}"
        return f"configs/{base}"

    # -- create / list / prune -----------------------------------------
    def create(self, tag: str = "manual", db_path: str = None) -> dict:
        os.makedirs(self.backup_dir, exist_ok=True)
        stamp = _dt.datetime.now().strftime("%Y%m%d_%H%M%S")
        safe_tag = re.sub(r"[^A-Za-z0-9_-]", "", str(tag or ""))[:16]
        name = f"{self.prefix}{stamp}{('_' + safe_tag) if safe_tag else ''}.zip"
        final_path = os.path.join(self.backup_dir, name)
        entries = []
        db_included = False
        with self._lock:
            fd, tmp_zip = tempfile.mkstemp(suffix=".zip", dir=self.backup_dir)
            os.close(fd)
            try:
                with zipfile.ZipFile(tmp_zip, "w", zipfile.ZIP_DEFLATED) as zf:
                    src_db = db_path or self._current_db_path()
                    if src_db and os.path.isfile(src_db):
                        tfd, tmp_db = tempfile.mkstemp(suffix=".db")
                        os.close(tfd)
                        try:
                            conn_src = sqlite3.connect(f"file:{src_db}?mode=ro", uri=True, timeout=5.0)
                            try:
                                conn_dst = sqlite3.connect(tmp_db)
                                try:
                                    conn_src.backup(conn_dst)
                                finally:
                                    conn_dst.close()
                            finally:
                                conn_src.close()
                            zf.write(tmp_db, DB_ARCNAME)
                            entries.append(DB_ARCNAME)
                            db_included = True
                        except (sqlite3.Error, OSError):
                            db_included = False
                        finally:
                            try:
                                os.remove(tmp_db)
                            except OSError:
                                pass
                    for path in self._extra_files():
                        arc = self._arcname_for(path)
                        try:
                            if path.lower().endswith(".json"):
                                with open(path, "r", encoding="utf-8") as fh:
                                    loaded = json.load(fh)
                                safe_obj = redact_secrets(loaded)
                                zf.writestr(arc, json.dumps(safe_obj, ensure_ascii=False, indent=2))
                            else:
                                zf.write(path, arc)
                            entries.append(arc)
                        except (OSError, ValueError):
                            continue
                    manifest = {
                        "ops_version": OPS_VERSION,
                        "created": _utc_iso(),
                        "tag": safe_tag or "manual",
                        "db_included": db_included,
                        "secrets_redacted": True,
                        "entries": entries,
                        "host": os.environ.get("COMPUTERNAME") or os.environ.get("HOSTNAME") or "",
                    }
                    zf.writestr(MANIFEST_ARCNAME, json.dumps(manifest, ensure_ascii=False, indent=2))
                os.replace(tmp_zip, final_path)
            except (OSError, zipfile.BadZipFile):
                try:
                    os.remove(tmp_zip)
                except OSError:
                    pass
                return {"ok": False, "err": "khong tao duoc ban sao luu"}
        self.prune()
        try:
            size_kb = round(os.path.getsize(final_path) / 1024.0, 1)
        except OSError:
            size_kb = 0.0
        return {
            "ok": True,
            "name": name,
            "path": final_path,
            "size_kb": size_kb,
            "tag": safe_tag or "manual",
            "db_included": db_included,
            "entries": entries,
            "created": _utc_iso(),
        }

    def list_backups(self) -> list:
        out = []
        try:
            names = os.listdir(self.backup_dir)
        except OSError:
            return []
        for nm in names:
            if not nm.startswith(self.prefix) or not nm.lower().endswith(".zip"):
                continue
            full = os.path.join(self.backup_dir, nm)
            try:
                st = os.stat(full)
            except OSError:
                continue
            out.append({
                "name": nm,
                "size_kb": round(st.st_size / 1024.0, 1),
                "mtime": _dt.datetime.fromtimestamp(st.st_mtime).isoformat(timespec="seconds"),
            })
        out.sort(key=lambda d: d["name"], reverse=True)
        return out

    def prune(self, keep: int = None) -> int:
        keep_n = max(1, int(keep if keep is not None else self.keep))
        removed = 0
        for item in self.list_backups()[keep_n:]:
            try:
                os.remove(os.path.join(self.backup_dir, item["name"]))
                removed += 1
            except OSError:
                continue
        return removed

    def open_backup(self, name: str):
        """Doc bytes cua mot ban sao luu da co (chi theo basename)."""
        base = os.path.basename(str(name or ""))
        if not base or not _SAFE_NAME_RE.match(base) or not base.startswith(self.prefix):
            return None
        full = os.path.join(self.backup_dir, base)
        if not os.path.isfile(full):
            return None
        try:
            with open(full, "rb") as fh:
                return fh.read()
        except OSError:
            return None

    # -- restore --------------------------------------------------------
    def restore(self, zip_bytes: bytes, allow_db: bool = True) -> dict:
        if not zip_bytes:
            return {"ok": False, "err": "payload rong"}
        try:
            zf = zipfile.ZipFile(io.BytesIO(zip_bytes))
        except (zipfile.BadZipFile, OSError):
            return {"ok": False, "err": "tep zip khong hop le"}

        restored, skipped = [], []
        staged = []  # (tmp_path, dest_path)
        db_tmp = None
        try:
            with zf:
                names = zf.namelist()
                if not names:
                    return {"ok": False, "err": "zip rong"}
                if len(names) > 500:
                    return {"ok": False, "err": "qua nhieu tep trong zip"}
                for nm in names:
                    norm = str(nm).replace("\\", "/")
                    if norm == MANIFEST_ARCNAME:
                        continue
                    parts = norm.split("/")
                    if norm.startswith("/") or ".." in parts or ":" in norm:
                        return {"ok": False, "err": f"duong dan khong an toan: {nm}"}
                    if norm == DB_ARCNAME:
                        if not allow_db:
                            skipped.append(nm)
                            continue
                        fd, tmp_db = tempfile.mkstemp(suffix=".db")
                        os.close(fd)
                        with zf.open(nm) as src, open(tmp_db, "wb") as dst:
                            while True:
                                chunk = src.read(65536)
                                if not chunk:
                                    break
                                dst.write(chunk)
                        db_tmp = tmp_db
                        continue
                    if not norm.startswith(_ALLOWED_RESTORE_PREFIXES):
                        skipped.append(nm)
                        continue
                    base = parts[-1]
                    if not _SAFE_NAME_RE.match(base) or not base.lower().endswith(".json"):
                        skipped.append(nm)
                        continue
                    dest_dir = self.data_dir if norm.startswith("data/") else self.configs_dir
                    dest = os.path.join(dest_dir, base)
                    fd, tmp = tempfile.mkstemp(suffix=".json", dir=dest_dir)
                    os.close(fd)
                    with zf.open(nm) as src, open(tmp, "wb") as dst:
                        while True:
                            chunk = src.read(65536)
                            if not chunk:
                                break
                            dst.write(chunk)
                    staged.append((tmp, dest))
        except (OSError, zipfile.BadZipFile, KeyError) as exc:
            for tmp, _ in staged:
                try:
                    os.remove(tmp)
                except OSError:
                    pass
            if db_tmp:
                try:
                    os.remove(db_tmp)
                except OSError:
                    pass
            return {"ok": False, "err": f"loi giai nen: {exc}"}

        pre = self.create(tag="prerestore")

        for tmp, dest in staged:
            try:
                if dest.lower().endswith(".json") and os.path.isfile(dest):
                    try:
                        with open(dest, "r", encoding="utf-8") as fh:
                            existing_obj = json.load(fh)
                        with open(tmp, "r", encoding="utf-8") as fh:
                            incoming_obj = json.load(fh)
                        merged_obj = merge_preserve_secrets(incoming_obj, existing_obj)
                        with open(tmp, "w", encoding="utf-8") as fh:
                            json.dump(merged_obj, fh, ensure_ascii=False, indent=2)
                    except (OSError, ValueError):
                        pass
                os.replace(tmp, dest)
                restored.append(os.path.basename(dest))
            except OSError:
                try:
                    os.remove(tmp)
                except OSError:
                    pass
                skipped.append(os.path.basename(dest))

        db_restored = False
        if db_tmp:
            try:
                if callable(self.db_restore_fn):
                    db_restored = bool(self.db_restore_fn(db_tmp))
                else:
                    live = self._current_db_path()
                    if live:
                        os.replace(db_tmp, live)
                        db_restored = True
            except (OSError, sqlite3.Error):
                db_restored = False
            finally:
                if os.path.exists(db_tmp):
                    try:
                        os.remove(db_tmp)
                    except OSError:
                        pass

        return {
            "ok": True,
            "restored": restored,
            "skipped": skipped,
            "db_restored": db_restored,
            "pre_restore_backup": pre.get("name") if pre.get("ok") else None,
        }


# ============================================================================
# 3) Prometheus metrics registry
# ============================================================================
class MetricsRegistry:
    """Bo dem & gauge gon nhe, gioi han so series de khong phinh bo nho."""

    def __init__(self, max_series: int = 500):
        self.max_series = max(50, int(max_series))
        self._lock = threading.Lock()
        self._counters = {}
        self._gauges = {}
        self._dropped = 0

    @staticmethod
    def _sanitize_name(name: str) -> str:
        clean = _METRIC_NAME_RE.sub("_", str(name or "metric").strip())
        clean = clean.lstrip("0123456789")
        return clean or "metric"

    @staticmethod
    def _sanitize_labels(labels) -> tuple:
        if not labels:
            return ()
        items = []
        for k, v in dict(labels).items():
            key = _METRIC_LABEL_RE.sub("_", str(k))
            items.append((key, str(v)))
        return tuple(sorted(items))

    def _key(self, name: str, labels) -> tuple:
        return (self._sanitize_name(name), self._sanitize_labels(labels))

    def _guard(self, store: dict, key: tuple) -> bool:
        if key in store:
            return True
        if (len(self._counters) + len(self._gauges)) >= self.max_series:
            self._dropped += 1
            return False
        return True

    def inc(self, name: str, value: float = 1.0, labels=None) -> float:
        try:
            delta = float(value)
        except (TypeError, ValueError):
            return 0.0
        if not math.isfinite(delta):
            return 0.0
        key = self._key(name, labels)
        with self._lock:
            if not self._guard(self._counters, key):
                return 0.0
            self._counters[key] = self._counters.get(key, 0.0) + delta
            return self._counters[key]

    def set(self, name: str, value: float, labels=None) -> float:
        try:
            val = float(value)
        except (TypeError, ValueError):
            return 0.0
        if not math.isfinite(val):
            return 0.0
        key = self._key(name, labels)
        with self._lock:
            if not self._guard(self._gauges, key):
                return 0.0
            self._gauges[key] = val
            return val

    def get(self, name: str, labels=None) -> float:
        key = self._key(name, labels)
        with self._lock:
            if key in self._counters:
                return self._counters[key]
            return self._gauges.get(key, 0.0)

    def snapshot(self) -> dict:
        with self._lock:
            out = {}
            for (nm, labels), val in self._counters.items():
                out[_format_series(nm, labels)] = val
            for (nm, labels), val in self._gauges.items():
                out[_format_series(nm, labels)] = val
            out["_series"] = len(self._counters) + len(self._gauges)
            out["_dropped"] = self._dropped
            return out

    def render(self) -> str:
        with self._lock:
            counters = dict(self._counters)
            gauges = dict(self._gauges)
            dropped = self._dropped
        lines = []
        by_name = collections.defaultdict(list)
        for (nm, labels), val in counters.items():
            by_name[nm].append((labels, val))
        for nm in sorted(by_name):
            lines.append(f"# TYPE {nm} counter")
            for labels, val in sorted(by_name[nm]):
                lines.append(f"{_format_series(nm, labels)} {_fmt_num(val)}")
        gauge_groups = collections.defaultdict(list)
        for (nm, labels), val in gauges.items():
            gauge_groups[nm].append((labels, val))
        for nm in sorted(gauge_groups):
            lines.append(f"# TYPE {nm} gauge")
            for labels, val in sorted(gauge_groups[nm]):
                lines.append(f"{_format_series(nm, labels)} {_fmt_num(val)}")
        lines.append("# TYPE gcs_metrics_series_dropped_total counter")
        lines.append(f"gcs_metrics_series_dropped_total {_fmt_num(dropped)}")
        return "\n".join(lines) + "\n"


def _escape_label(value: str) -> str:
    return str(value).replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ")


def _format_series(name: str, labels: tuple) -> str:
    if not labels:
        return name
    inner = ",".join(f'{k}="{_escape_label(v)}"' for k, v in labels)
    return f"{name}{{{inner}}}"


def _fmt_num(value: float) -> str:
    try:
        val = float(value)
    except (TypeError, ValueError):
        return "0"
    if not math.isfinite(val):
        return "0"
    if abs(val - round(val)) < 1e-9:
        return str(int(round(val)))
    return f"{val:.6g}"


# ============================================================================
# 4) Daily digest helpers
# ============================================================================
def format_uptime(seconds) -> str:
    """Doi so giay thanh chuoi de doc, vi du '2d 4h 12m'."""
    try:
        total = max(0, int(float(seconds or 0)))
    except (TypeError, ValueError):
        total = 0
    days, rem = divmod(total, 86400)
    hours, rem = divmod(rem, 3600)
    minutes, secs = divmod(rem, 60)
    if days:
        return f"{days}d {hours}h {minutes}m"
    if hours:
        return f"{hours}h {minutes}m"
    if minutes:
        return f"{minutes}m {secs}s"
    return f"{secs}s"


def _dash(value) -> str:
    """Tra ve '—' khi gia tri thieu, khong bao gio bia so."""
    if value is None:
        return "—"
    text = str(value).strip()
    return text if text else "—"


def _num_or_dash(value, digits: int = 2) -> str:
    try:
        val = float(value)
    except (TypeError, ValueError):
        return "—"
    if not math.isfinite(val):
        return "—"
    return f"{val:.{digits}f}"


def build_daily_digest(uptime_s: float = 0, nodes: dict = None, db_summary: dict = None,
                       audit_stats: dict = None, backups: list = None, telemetry: dict = None,
                       is_demo: bool = False, extra_lines: list = None) -> str:
    """Tong hop bao cao van hanh ngay (markdown) de gui Discord / luu file."""
    nodes = nodes if isinstance(nodes, dict) else {}
    tele = telemetry if isinstance(telemetry, dict) else {}
    db_summary = db_summary if isinstance(db_summary, dict) else {}
    audit_stats = audit_stats if isinstance(audit_stats, dict) else {}
    backups = backups if isinstance(backups, list) else []

    lines = []
    lines.append("**ChemStation AI - Bao cao van hanh ngay**")
    lines.append(f"Uptime: `{format_uptime(uptime_s)}`  |  Che do: `{'DEMO' if is_demo else 'LIVE'}`")
    lines.append("")
    lines.append("**Trang thai node**")
    for name, label in (("esp32_s3", "Phao ESP32-S3"), ("esp32_gcs", "Tram bo GCS"), ("esp32_cam", "ESP32-CAM")):
        node = nodes.get(name) if isinstance(nodes.get(name), dict) else {}
        online = bool(node.get("online"))
        age = node.get("age_s")
        state = "ONLINE" if online else "OFFLINE"
        age_txt = f"{_num_or_dash(age, 0)}s truoc" if age is not None else "chua co du lieu"
        lines.append(f"- {label}: `{state}` ({age_txt})")
    lines.append("")
    lines.append("**Nuoc (lan doc moi nhat)**")
    lines.append(
        "pH `{ph}`  |  DO `{do}` mg/L  |  TDS `{tds}` ppm  |  NTU `{ntu}`  |  Nhiet do `{temp}` C".format(
            ph=_num_or_dash(tele.get("ph")),
            do=_num_or_dash(tele.get("do")),
            tds=_num_or_dash(tele.get("tds"), 1),
            ntu=_num_or_dash(tele.get("ntu"), 1),
            temp=_num_or_dash(tele.get("temp"), 1),
        )
    )
    bat = tele.get("bat")
    batpct = tele.get("batpct")
    lines.append(
        "Pin `{bat}` V (`{pct}`%)  |  Dong `{amp}` A  |  Cong suat `{watt}` W  |  Seq `{seq}`".format(
            bat=_num_or_dash(bat),
            pct=_dash(batpct if batpct is not None else None),
            amp=_num_or_dash(tele.get("amp"), 2),
            watt=_num_or_dash(tele.get("watt"), 2),
            seq=_dash(tele.get("seq")),
        )
    )
    lines.append("")
    if db_summary:
        lines.append("**Co so du lieu**")
        lines.append(
            "- Ban ghi: `{rows}`  |  Kich thuoc: `{size}` KB".format(
                rows=_dash(db_summary.get("row_count", db_summary.get("rows"))),
                size=_num_or_dash(db_summary.get("size_kb"), 1),
            )
        )
    if audit_stats:
        lines.append(
            "- Audit: `{entries}` ban ghi, `{size}` KB".format(
                entries=_dash(audit_stats.get("entries")),
                size=_num_or_dash(audit_stats.get("size_kb"), 1),
            )
        )
    if backups:
        newest = backups[0] if isinstance(backups[0], dict) else {}
        lines.append(f"- Sao luu moi nhat: `{_dash(newest.get('name'))}` (`{_num_or_dash(newest.get('size_kb'), 1)}` KB)")
    for extra in (extra_lines or []):
        text = str(extra).strip()
        if text:
            lines.append(f"- {text}")
    return "\n".join(lines)
