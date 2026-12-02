#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
1103_UART_Mobile_Web host gateway.

Role: serial-to-HTTP bridge. The STM32 board has NO Wi-Fi; the Windows PC
owns the USB serial port and serves the page to the phone over the LAN.

Serial link (USART1, 115200 8N1) -- MCU -> PC text lines, each \r\n terminated:
    ENV,<ti>,<td>,<hi>,<hd>,<seq>,<tick_ms>
    ERR,<code>,<seq>
    ACK,OK | ACK,REJECT
PC -> MCU:
    0xFF                                  (single byte: reset RX frame boundary)
    TIME,<y>,<m>,<d>,<w>,<h>,<mi>,<s>\r\n  (text downlink)
    or 7 raw bytes [y-2000,m,d,w,h,mi,s]  (legacy-compatible; same 0xFF probe)

Behaviour required by the lab:
  * Keeps the newest VALID sample and its RECEIVE time (PC clock).
  * Web page polls /api/state every second; a page view never re-opens the
    port and never triggers a new sensor read.
  * No valid sample for > 7 s  -> data stale (expired).
  * Serial disconnected        -> status never "normal".
  * Sensor failure             -> keep previous reading, mark abnormal.
  * History: at most 180 samples, in memory only (lost on restart).
  * POST /api/sync uses the PC's local date/time; returns HTTP 202 = QUEUED,
    NOT success. Success/failure is only known after an ACK line arrives.
"""

from __future__ import annotations

import argparse
import collections
import json
import threading
import time
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Deque, Optional
from urllib.parse import urlparse

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover - dependency hint
    raise SystemExit("pyserial is required:  python -m pip install pyserial")


HISTORY_MAX = 180
STALE_AFTER_S = 7.0
WEEKDAY_MON_IS_1 = True  # protocol: 1=Mon ... 7=Sun


class GatewayState:
    """Shared state between the serial thread and the HTTP threads."""

    def __init__(self) -> None:
        self.lock = threading.RLock()
        self.serial_ok = False
        self.port_name = ""
        self.last_error = ""

        self.latest: Optional[dict] = None      # last VALID sample
        self.latest_recv_ts: Optional[float] = None
        self.history: Deque[dict] = collections.deque(maxlen=HISTORY_MAX)

        self.sensor_status = "WAIT"             # WAIT / OK / FAIL:<code>
        self.last_event = "no data yet"
        self.sample_seq = 0

        # Sync (time calibration) state machine
        self.sync_pending = False
        self.sync_queued_at: Optional[float] = None
        self.sync_result = "NOT_REQUESTED"      # NOT_REQUESTED/QUEUED/OK/REJECTED/TIMEOUT
        self.sync_detail = ""
        self.sync_sent_time = ""
        self.sync_frame_sent = False            # guard: send 0xFF+TIME only once
        self.ser = None                         # live serial handle (serial thread owns it)

    # ---- serial thread -----------------------------------------------------
    def set_port(self, name: str, ok: bool, err: str = "") -> None:
        with self.lock:
            self.port_name = name
            self.serial_ok = ok
            if err:
                self.last_error = err

    def on_env(self, ti: int, td: int, hi: int, hd: int, seq: int,
               tick_ms: int) -> None:
        recv = time.time()
        # DHT11 decimal byte is a single digit (0.1 degC / 0.1 %RH steps).
        temp = float(f"{ti}.{td % 10}")
        humi = float(f"{hi}.{hd % 10}")
        sample = {
            "temp": temp,
            "humi": humi,
            "seq": seq,
            "device_ms": tick_ms,
            "recv_ts": recv,
            "recv_time": datetime.fromtimestamp(recv).strftime("%H:%M:%S"),
        }
        with self.lock:
            self.latest = sample
            self.latest_recv_ts = recv
            self.history.append(sample)
            self.sensor_status = "OK"
            self.sample_seq = seq
            self.last_event = f"ENV seq={seq}"

    def on_err(self, code: str, seq: int) -> None:
        with self.lock:
            self.sensor_status = f"FAIL:{code}"
            self.sample_seq = seq
            self.last_event = f"ERR {code} seq={seq}"
            # Previous reading is intentionally kept.

    def on_ack(self, result: str) -> None:
        with self.lock:
            if self.sync_pending:
                self.sync_pending = False
                self.sync_result = "OK" if result == "OK" else "REJECTED"
                self.sync_detail = "ACK," + result
                self.last_event = f"time sync {self.sync_result}"

    def queue_sync(self, payload: str, raw: bytes) -> bool:
        """Queue the time-sync frame. Sends 0xFF boundary probe + TIME text.

        Returns True only if bytes were handed to the serial port. HTTP 202
        still only means QUEUED - success requires a later ACK line.
        """
        with self.lock:
            if not self.serial_ok or self.ser is None:
                return False
            if self.sync_pending:
                return False
            try:
                # 0xFF first: reset the device's partial-frame boundary.
                self.ser.write(b"\xFF")
                self.ser.flush()
                time.sleep(0.02)
                self.ser.write(payload.encode("ascii"))
                self.ser.flush()
            except Exception:  # noqa: BLE001 - serial failure -> not queued
                return False

            self.sync_pending = True
            self.sync_queued_at = time.time()
            self.sync_result = "QUEUED"
            self.sync_detail = "sent 0xFF + TIME; awaiting ACK"
            self.sync_sent_time = payload
            self.sync_frame_sent = True
            self.last_event = "time sync queued (HTTP 202)"
            return True

    # ---- HTTP thread -------------------------------------------------------
    def snapshot(self) -> dict:
        now = time.time()
        with self.lock:
            age = None
            if self.latest_recv_ts is not None:
                age = max(0.0, now - self.latest_recv_ts)
            stale = (age is None) or (age > STALE_AFTER_S)

            if self.sync_pending and self.sync_queued_at is not None:
                if now - self.sync_queued_at > 5.0:
                    self.sync_pending = False
                    self.sync_result = "TIMEOUT"
                    self.sync_detail = "no ACK within 5 s"

            link = "CONNECTED" if self.serial_ok else "DISCONNECTED"
            if not self.serial_ok:
                display_status = "DISCONNECTED"
            elif stale:
                display_status = "EXPIRED"
            elif self.sensor_status.startswith("FAIL"):
                display_status = "SENSOR_ERROR"
            elif self.sensor_status == "OK":
                display_status = "NORMAL"
            else:
                display_status = "WAITING"

            history = [{
                "temp": s["temp"],
                "humi": s["humi"],
                "seq": s["seq"],
                "recv_time": s["recv_time"],
            } for s in self.history]

            return {
                "server_time": datetime.fromtimestamp(now).strftime("%H:%M:%S"),
                "link": link,
                "port": self.port_name,
                "status": display_status,
                "sensor": self.sensor_status,
                "stale": stale,
                "age": round(age, 1) if age is not None else None,
                "sample": self.latest,
                "history": history,
                "history_count": len(history),
                "sample_seq": self.sample_seq,
                "sync_result": self.sync_result,
                "sync_detail": self.sync_detail,
                "sync_sent_time": self.sync_sent_time,
                "last_event": self.last_event,
                "last_error": self.last_error,
            }


STATE = GatewayState()


def py_weekday_to_protocol(dt: datetime) -> int:
    """datetime.weekday(): Mon=0..Sun=6 -> protocol: Mon=1..Sun=7."""
    return dt.weekday() + 1 if WEEKDAY_MON_IS_1 else (dt.weekday() + 1) % 7 + 1


def build_time_frame(dt: datetime) -> tuple[str, bytes]:
    text = (f"TIME,{dt.year},{dt.month},{dt.day},{py_weekday_to_protocol(dt)},"
            f"{dt.hour},{dt.minute},{dt.second}\r\n")
    raw = bytes([(dt.year - 2000) & 0xFF, dt.month, dt.day,
                 py_weekday_to_protocol(dt), dt.hour, dt.minute, dt.second])
    return text, raw


# ---------------------------------------------------------------------------
# Serial worker
# ---------------------------------------------------------------------------
def serial_worker(port: Optional[str], baud: int, stop_event: threading.Event) -> None:
    line_buf = bytearray()

    def open_port() -> Optional[serial.Serial]:
        candidates = [port] if port else [p.device for p in list_ports.comports()]
        for name in candidates:
            if not name:
                continue
            try:
                s = serial.Serial(name, baudrate=baud, bytesize=8, parity="N",
                                  stopbits=1, timeout=0.2, rtscts=False,
                                  dsrdtr=False, xonxoff=False)
                STATE.set_port(name, True)
                with STATE.lock:
                    STATE.ser = s
                print(f"[serial] opened {name} @ {baud} 8N1", flush=True)
                return s
            except Exception as exc:  # noqa: BLE001 - report and try next
                STATE.set_port(name, False, str(exc))
        return None

    ser = open_port()
    while not stop_event.is_set():
        if ser is None or not ser.is_open:
            STATE.set_port(port or "", False, "port not open")
            time.sleep(1.0)
            ser = open_port()
            continue

        try:
            data = ser.read(256)
            if data:
                for byte in data:
                    if byte == 0x0A:  # \n ends a line
                        line = line_buf.decode("ascii", errors="replace").strip()
                        line_buf.clear()
                        handle_line(line)
                    elif byte not in (0x0D,):  # skip \r
                        line_buf.append(byte)
                        if len(line_buf) > 256:
                            line_buf.clear()
        except (serial.SerialException, OSError) as exc:
            print(f"[serial] read error: {exc}", flush=True)
            STATE.set_port(ser.portstr, False, str(exc))
            with STATE.lock:
                STATE.ser = None
            try:
                ser.close()
            except Exception:  # noqa: BLE001
                pass
            ser = None

    if ser is not None and ser.is_open:
        ser.close()


def handle_line(line: str) -> None:
    if not line:
        return
    parts = line.split(",")
    try:
        if parts[0] == "ENV" and len(parts) >= 7:
            STATE.on_env(int(parts[1]), int(parts[2]), int(parts[3]),
                         int(parts[4]), int(parts[5]), int(parts[6]))
        elif parts[0] == "ERR" and len(parts) >= 3:
            STATE.on_err(parts[1], int(parts[2]))
        elif parts[0] == "ACK" and len(parts) >= 2:
            STATE.on_ack(parts[1])
    except (ValueError, IndexError) as exc:
        print(f"[serial] malformed line: {line!r} ({exc})", flush=True)


# ---------------------------------------------------------------------------
# HTTP server
# ---------------------------------------------------------------------------
PAGE = r"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>ENV / STATION · 1103_UART_Mobile_Web</title>
<style>
  :root{
    --bg:#0a1420; --panel:#0f2030; --panel2:#12293b; --line:#1d3b52;
    --txt:#e7f4ff; --muted:#7fa3ba; --cyan:#57e0d8; --blue:#6cb8ff;
    --amber:#ffb547; --red:#ff6b6b; --green:#42d392;
  }
  *{box-sizing:border-box}
  body{margin:0;background:radial-gradient(1200px 600px at 20% -10%,#123049 0%,var(--bg) 55%);
       color:var(--txt);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;
       min-height:100vh;padding:18px}
  .wrap{max-width:1180px;margin:0 auto}
  .top{display:flex;justify-content:space-between;align-items:baseline;gap:12px;
       border-bottom:1px solid var(--line);padding-bottom:10px;margin-bottom:18px;flex-wrap:wrap}
  .brand{font-size:13px;letter-spacing:.32em;color:var(--cyan)}
  .meta{font-size:12px;color:var(--muted)}
  .grid{display:grid;grid-template-columns:1fr 1fr;gap:16px}
  @media(max-width:820px){.grid{grid-template-columns:1fr}}
  .card{background:linear-gradient(160deg,var(--panel2),var(--panel));border:1px solid var(--line);
        border-radius:14px;padding:18px;box-shadow:0 12px 32px rgba(0,0,0,.28)}
  .label{font-size:11px;letter-spacing:.18em;color:var(--muted);text-transform:uppercase}
  .hero{font-size:clamp(46px,11vw,92px);font-weight:650;line-height:1.05;margin:6px 0 2px}
  .temp{color:var(--cyan)} .humi{color:var(--blue)}
  .unit{font-size:.34em;color:var(--muted);margin-left:8px}
  .sub{font-size:12px;color:var(--muted);margin-top:4px}
  .row{display:flex;justify-content:space-between;gap:12px;padding:9px 0;border-bottom:1px dashed var(--line);font-size:13px}
  .row:last-child{border-bottom:0}
  .v{color:var(--txt);font-variant-numeric:tabular-nums}
  .badge{display:inline-block;padding:3px 10px;border-radius:999px;font-size:11px;letter-spacing:.08em}
  .b-normal{background:rgba(66,211,146,.14);color:var(--green)}
  .b-expired{background:rgba(255,181,71,.14);color:var(--amber)}
  .b-error{background:rgba(255,107,107,.14);color:var(--red)}
  .b-wait{background:rgba(127,163,186,.14);color:var(--muted)}
  button{width:100%;margin-top:14px;padding:12px;border:1px solid var(--cyan);border-radius:10px;
         background:rgba(87,224,216,.10);color:var(--cyan);font-size:14px;letter-spacing:.1em;cursor:pointer}
  button:disabled{opacity:.45;cursor:not-allowed}
  .note{font-size:11px;color:var(--muted);margin-top:8px;line-height:1.5}
  svg{width:100%;height:190px;display:block}
</style>
</head>
<body>
<div class="wrap">
  <div class="top">
    <div class="brand">ENV / STATION &nbsp;·&nbsp; STM32 · DHT11</div>
    <div class="meta" id="meta">connecting…</div>
  </div>
  <div class="grid">
    <div class="card">
      <div class="label">环境温度 / TEMPERATURE</div>
      <div class="hero temp"><span id="temp">--.-</span><span class="unit">°C</span></div>
      <div class="sub" id="tempSub">MIN -- / MAX --</div>
      <div class="label" style="margin-top:22px">相对湿度 / HUMIDITY</div>
      <div class="hero humi"><span id="humi">--.-</span><span class="unit">%RH</span></div>
      <div class="sub" id="humiSub">MIN -- / MAX --</div>
      <div class="label" style="margin-top:18px">环境趋势 / TREND</div>
      <svg id="chart" viewBox="0 0 520 190" preserveAspectRatio="none"></svg>
      <div class="sub">180 SAMPLES · 各曲线独立量程</div>
    </div>
    <div class="card">
      <div class="label">链路状态 / STATUS</div>
      <div style="margin:10px 0 16px"><span id="status" class="badge b-wait">WAITING</span></div>
      <div class="row"><span>电脑接收时间</span><span class="v" id="recv">--:--:--</span></div>
      <div class="row"><span>采集序号</span><span class="v" id="seq">0</span></div>
      <div class="row"><span>数据时效</span><span class="v" id="age">--</span></div>
      <div class="row"><span>串口端口</span><span class="v" id="port">-</span></div>
      <div class="row"><span>校时结果</span><span class="v" id="sync">NOT_REQUESTED</span></div>
      <div class="row"><span>最近事件</span><span class="v" id="event">-</span></div>
      <button id="syncBtn" onclick="doSync()">校时 / SYNC TO PC TIME</button>
      <div class="note" id="syncNote">点击后采用电脑本地日期时间；HTTP 202 仅表示任务排队，成功与否以 TIME 确认（ACK）为准。</div>
    </div>
  </div>
</div>
<script>
const $ = id => document.getElementById(id);
let chartData = [];

function statusClass(s){
  if(s==='NORMAL') return 'b-normal';
  if(s==='EXPIRED'||s==='SENSOR_ERROR') return 'b-error';
  if(s==='DISCONNECTED') return 'b-error';
  return 'b-wait';
}
function render(d){
  $('meta').textContent = `服务器 ${d.server_time} · ${d.link} · ${d.history_count}/${180} 样本`;
  const s = d.sample || {};
  $('temp').textContent = s.temp!=null ? s.temp.toFixed(1) : '--.-';
  $('humi').textContent = s.humi!=null ? s.humi.toFixed(1) : '--.-';
  const ts=(d.history||[]).map(x=>x.temp).filter(v=>isFinite(v));
  const hs=(d.history||[]).map(x=>x.humi).filter(v=>isFinite(v));
  $('tempSub').textContent = ts.length ? `MIN ${Math.min(...ts).toFixed(1)} / MAX ${Math.max(...ts).toFixed(1)}` : 'MIN -- / MAX --';
  $('humiSub').textContent = hs.length ? `MIN ${Math.min(...hs).toFixed(1)} / MAX ${Math.max(...hs).toFixed(1)}` : 'MIN -- / MAX --';
  $('status').textContent = d.status; $('status').className = 'badge '+statusClass(d.status);
  $('recv').textContent = s.recv_time || '--:--:--';
  $('seq').textContent = d.sample_seq || 0;
  $('age').textContent = d.age!=null ? d.age+' 秒前' : '--';
  $('port').textContent = d.port || '-';
  $('sync').textContent = d.sync_result + (d.sync_detail ? ' · '+d.sync_detail : '');
  $('event').textContent = d.last_event || '-';
  $('syncBtn').disabled = (d.link!=='CONNECTED') || (d.sync_result==='QUEUED');
  chartData = d.history||[]; drawChart();
}
function drawChart(){
  const svg=$('chart'), W=520,H=190,P=8;
  if(!chartData.length){svg.innerHTML='';return;}
  const t=chartData.map(x=>x.temp), h=chartData.map(x=>x.humi);
  const tmin=Math.min(...t),tmax=Math.max(...t),hmin=Math.min(...h),hmax=Math.max(...h);
  const tr=(tmax-tmin)||1, hr=(hmax-hmin)||1;
  const px=i=>P+i*(W-2*P)/Math.max(1,chartData.length-1);
  const pyT=v=>H-P-((v-tmin)/tr)*(H-2*P);
  const pyH=v=>H-P-((v-hmin)/hr)*(H-2*P);
  const path=(fn)=>chartData.map((_,i)=>`${i?'L':'M'}${px(i).toFixed(1)},${fn(i).toFixed(1)}`).join(' ');
  svg.innerHTML=
    `<path d="${path(i=>pyT(chartData[i].temp))}" fill="none" stroke="#57e0d8" stroke-width="2"/>`+
    `<path d="${path(i=>pyH(chartData[i].humi))}" fill="none" stroke="#6cb8ff" stroke-width="2"/>`;
}
async function poll(){
  try{ const r=await fetch('/api/state',{cache:'no-store'}); render(await r.json()); }
  catch(e){ /* server restarting */ }
}
async function doSync(){
  try{
    const r=await fetch('/api/sync',{method:'POST'});
    const d=await r.json();
    $('syncNote').textContent = r.status===202
      ? '已排队（HTTP 202）：等待开发板 TIME 确认，结果见“校时结果”。'
      : d.error || '请求失败';
  }catch(e){ $('syncNote').textContent='请求失败：'+e; }
  poll();
}
poll(); setInterval(poll,1000);
</script>
</body>
</html>
"""


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args) -> None:
        print("[http] " + (fmt % args), flush=True)

    def _send(self, code: int, body: bytes, ctype: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:  # noqa: N802
        path = urlparse(self.path).path
        if path in ("/", "/index.html"):
            self._send(200, PAGE.encode("utf-8"), "text/html; charset=utf-8")
        elif path == "/api/state":
            body = json.dumps(STATE.snapshot(), ensure_ascii=False).encode("utf-8")
            self._send(200, body, "application/json; charset=utf-8")
        elif path == "/api/health":
            body = json.dumps({"ok": True, **STATE.snapshot()},
                              ensure_ascii=False).encode("utf-8")
            self._send(200, body, "application/json; charset=utf-8")
        else:
            self._send(404, b"not found", "text/plain")

    def do_POST(self) -> None:  # noqa: N802
        path = urlparse(self.path).path
        if path == "/api/sync":
            now = datetime.now()  # PC LOCAL date and time
            text, raw = build_time_frame(now)
            if STATE.queue_sync(text, raw):
                # HTTP 202 = accepted/queued, NOT calibration success.
                self._send(202, json.dumps({
                    "status": "QUEUED",
                    "message": "time request queued; awaiting device ACK",
                    "sent_time": text.strip(),
                }, ensure_ascii=False).encode("utf-8"),
                    "application/json; charset=utf-8")
            else:
                self._send(503, json.dumps({
                    "error": "serial link unavailable or another sync pending"
                }, ensure_ascii=False).encode("utf-8"),
                    "application/json; charset=utf-8")
        else:
            self._send(404, b"not found", "text/plain")


def main() -> None:
    ap = argparse.ArgumentParser(description="1103_UART_Mobile_Web serial-to-HTTP gateway")
    ap.add_argument("--port", default=None,
                    help="COM port, e.g. COM5. Omit to auto-detect first port.")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--host", default="0.0.0.0",
                    help="bind address; 0.0.0.0 lets the phone reach this PC")
    ap.add_argument("--http-port", type=int, default=8765)
    args = ap.parse_args()

    stop = threading.Event()
    t = threading.Thread(target=serial_worker,
                         args=(args.port, args.baud, stop), daemon=True)
    t.start()

    server = ThreadingHTTPServer((args.host, args.http_port), Handler)
    print(f"[http] serving http://0.0.0.0:{args.http_port}  "
          f"(phone: http://<PC-IP>:{args.http_port})", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        server.server_close()
        print("[main] stopped", flush=True)


if __name__ == "__main__":
    main()
