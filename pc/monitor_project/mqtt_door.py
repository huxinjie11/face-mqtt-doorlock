"""门锁 MQTT 客户端 (PC -> ESP32)

链路: 识别程序 --publish--> 本地 mosquitto --subscribe--> ESP32-S3 --> 灯亮 + 语音"开锁成功"

用法一（代码里用）:
    from mqtt_door import DoorMqtt
    door = DoorMqtt()            # 自动读取下面的常量
    door.connect()               # 失败不抛异常, 只打印告警, 不影响识别功能
    door.publish_unlock("xin", 0.83)   # 方案B: 持续在场只发 1 次, 离开再回来才重新发

用法二（命令行单独测）:
    python mqtt_door.py unlock
"""

from __future__ import annotations

import json
import time

# ==================== 必须和板端一致 ====================
# 【要改这里】换成"跑 mosquitto 的那台电脑"的局域网 IP
#   在 PC 上执行 ipconfig, 找 以太网/WLAN 的 IPv4 地址
BROKER_HOST = "192.168.111.108"
BROKER_PORT = 1883

TOPIC_CMD = "door/cmd"          # PC -> 板子
TOPIC_STATUS = "door/status"    # 板子 -> PC (回执)
TOPIC_ONLINE = "door/online"    # 板子在线状态 / 遗嘱

# 方案 B: "在场锁定"
#   - 同一个人一直待在画面里 -> 只播报 1 次(不再每 3 秒重复)
#   - 人离开画面超过 REENTER_GAP_SECONDS 后再回来 -> 重新播报
# 识别程序 20fps, 每帧都会调 publish_unlock, 所以用"多久没被看到"来判断人还在不在。
REENTER_GAP_SECONDS = 3.0


class DoorMqtt:
    """轻量封装: 连接失败不影响主程序, 只降级为"不联动"。"""

    def __init__(self, host: str = BROKER_HOST, port: int = BROKER_PORT, client_id: str = "pc-face-monitor"):
        """构造：只保存参数，真正连网在 connect() 里做。"""
        self.host = host
        self.port = port
        self.client_id = client_id
        self.client = None
        self.connected = False
        self.online = None            # 板子在线状态: True/False/None(未知)
        self._last_seen = {}          # 名字 -> 最后一次被看到的时间(在场锁定用)
        self._paho = None

    # ---------- 连接 ----------
    def connect(self, timeout: float = 3.0) -> bool:
        """连接 broker：兼容 paho 2.x/1.x；失败只告警不抛异常，绝不影响识别主流程。"""
        try:
            import paho.mqtt.client as mqtt
        except ImportError:
            print("[MQTT] 缺少 paho-mqtt, 请执行: pip install paho-mqtt")
            return False

        self._paho = mqtt
        try:
            # paho-mqtt 2.x 需要显式 callback API 版本, 1.x 没有这个参数
            self.client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION1, client_id=self.client_id)
        except (AttributeError, TypeError):
            self.client = mqtt.Client(client_id=self.client_id)

        self.client.on_connect = self._on_connect
        self.client.on_disconnect = self._on_disconnect
        self.client.on_message = self._on_message

        try:
            self.client.connect(self.host, self.port, keepalive=30)
        except Exception as e:                      # noqa: BLE001
            print(f"[MQTT] 连接 {self.host}:{self.port} 失败: {e}")
            print("[MQTT] 检查: mosquitto 是否已启动 / IP 是否正确 / 防火墙是否放行 1883")
            return False

        self.client.loop_start()

        deadline = time.time() + timeout
        while time.time() < deadline and not self.connected:
            time.sleep(0.05)
        if self.connected:
            print(f"[MQTT] 已连接 {self.host}:{self.port}")
        else:
            print("[MQTT] 连接超时(仍会在后台自动重连)")
        return self.connected

    # ---------- 回调 ----------
    def _on_connect(self, client, userdata, flags, rc):
        """连接成功回调：订阅 door/status 与 door/online。"""
        self.connected = (rc == 0)
        if self.connected:
            client.subscribe([(TOPIC_STATUS, 1), (TOPIC_ONLINE, 1)])
            print(f"[MQTT] 已订阅 {TOPIC_STATUS} / {TOPIC_ONLINE}")

    def _on_disconnect(self, client, userdata, rc):
        """掉线回调：标记未连接，提示后台会自动重连。"""
        self.connected = False
        print(f"[MQTT] 断开 (rc={rc}), 后台自动重连")

    def _on_message(self, client, userdata, msg):
        """收到板子消息：door/online 更新在线状态，door/status 打印回执。"""
        payload = msg.payload.decode("utf-8", errors="ignore")
        if msg.topic == TOPIC_ONLINE:
            self.online = (payload == "online")
            print(f"[MQTT] 板子状态: {payload}")
        else:
            print(f"[MQTT] 板子回执: {payload}")

    # ---------- 发送 ----------
    def publish_unlock(self, name: str = "", score: float = 0.0, force: bool = False) -> bool:
        """识别命中时每帧调用。

        方案 B（在场锁定）:
          同一个人持续在场 -> 只发 1 次；离开画面超过 REENTER_GAP_SECONDS 再出现 -> 重新发。
        force=True 用于"手动开锁"按钮，跳过在场判断。
        """
        now = time.time()

        if not force and name:
            last = self._last_seen.get(name)
            if last is not None and (now - last) < REENTER_GAP_SECONDS:
                # 人还在画面前面 -> 只刷新"最后一次被看到"的时间，不再重复播报
                self._last_seen[name] = now
                return False

        if self.client is None or not self.connected:
            print("[MQTT] 未连接, 命令未发送")
            return False

        body = json.dumps(
            {"cmd": "unlock", "name": name, "score": round(float(score), 3), "ts": int(now)},
            ensure_ascii=False,
        )
        info = self.client.publish(TOPIC_CMD, body, qos=1)
        ok = (info.rc == 0)
        if ok:
            if name:
                self._last_seen[name] = now
                if len(self._last_seen) > 64:      # 名字很少，顺手清一下防止无限增长
                    cutoff = now - REENTER_GAP_SECONDS
                    self._last_seen = {k: v for k, v in self._last_seen.items() if v > cutoff}
            print(f"[MQTT] 已发送 {TOPIC_CMD}: {body}")
        else:
            print(f"[MQTT] 发送失败 rc={info.rc}")
        return ok

    def close(self):
        """关闭客户端：停网络线程并断开（退出程序时调用）。"""
        if self.client is not None:
            try:
                self.client.loop_stop()
                self.client.disconnect()
            except Exception:                       # noqa: BLE001
                pass
        self.client = None
        self.connected = False


if __name__ == "__main__":
    import sys

    door = DoorMqtt()
    if not door.connect():
        print("连接失败, 退出")
        sys.exit(1)
    time.sleep(0.3)
    cmd = sys.argv[1] if len(sys.argv) > 1 else "unlock"
    if cmd == "unlock":
        door.publish_unlock("manual", 1.0, force=True)
    elif cmd == "ping":
        door.client.publish(TOPIC_CMD, json.dumps({"cmd": "ping"}), qos=1)
        print("已发送 ping")
    time.sleep(1.5)
    door.close()
