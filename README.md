# 基于人脸识别与 MQTT 的门锁联动监控系统

PC 端用摄像头做人脸识别，识别通过后通过 MQTT 下发开锁指令，ESP32-S3 板端收到后点灯 + 播报"门已开"，并把执行结果回执给 PC。PC 端界面实时显示抓拍画面、识别记录与门锁状态。

> 本项目在课程提供的模板框架上做跨设备联动改造：模板给的是"摄像头 + 人脸识别 + 界面"的骨架，门锁执行层、MQTT 链路、板端组件与分区调整是在此基础上补的。

## 架构

```
┌────────────────────────── PC（Windows） ──────────────────────────┐
│  PyQt5 界面 (pc/ui/monitor.ui)                                    │
│      │ 打开摄像头 / 触发识别                                      │
│  OpenCV + ONNX Runtime-free 的 cv2.dnn                            │
│      ├─ YuNet  人脸检测   models/face_detection_yunet_2023mar.onnx│
│      └─ SFace  特征比对   models/face_recognition_sface_2021dec.onnx
│      │ 余弦相似度 ≥ 阈值 → 命中姓名                               │
│  SQLite 人脸库  monitor_project/face_record.db（本地，不入库）    │
│      │                                                            │
│  paho-mqtt  →  mqtt://<broker>:1883   door/cmd                    │
└───────────────────────────────┬───────────────────────────────────┘
                                │  局域网 MQTT（mosquitto）
┌───────────────────────────────┴───────────────────────────────────┐
│  ESP32-S3（ESP-IDF v5.5）                                         │
│  BSP 组件：WIFI / I2C / XL9555 / AUDIO / WS2812_LED               │
│  DOOR_MQTT  订阅 door/cmd，解析 JSON 或纯文本 unlock              │
│  DOOR_CTRL  蓝灯(LEDC) + XL9555 拉高功放使能 + I2S 播 PCM         │
│  上行：door/status（回执）、door/online（在线状态 / 遗嘱）        │
└───────────────────────────────────────────────────────────────────┘
```

## 目录结构

```
face-mqtt-doorlock/
├── pc/                              上位机（Python）
│   ├── monitor_project/
│   │   ├── main.py                  界面 + 摄像头 + 识别流程（PyQt5）
│   │   ├── face_utils.py            YuNet/SFace 封装、SQLite 人脸库
│   │   ├── mqtt_door.py             MQTT 客户端、3 秒在场去重
│   │   └── models/                  模型存放位置（见该目录 README）
│   ├── ui/                          Qt Designer 界面与生成的 Ui_monitor.py
│   └── requirements.txt
├── firmware/esp32_wifi_mqtt/        ESP-IDF 工程
│   ├── main/esp32_wifi_mqtt.c       入口：NVS → 门锁外设 → WiFi → MQTT
│   ├── components/
│   │   ├── BSP/                     WIFI / I2C / XL9555 / AUDIO / WS2812_LED
│   │   ├── DOOR_CTRL/               开锁动作：灯、功放使能、语音播报
│   │   ├── DOOR_MQTT/               door/cmd 订阅与 door/status 回执
│   │   └── ONENET_MQTT/             课程模板自带的 OneNET 组件（本联动未用）
│   └── partitions.csv               app 分区 1MB → 4MB（放得下 PCM 音频）
├── broker/                          mosquitto 配置与启动脚本（Windows）
└── docs/ESP32门锁联动说明.md         实测配置、接线与踩坑记录
```

## 快速开始

### 1. 准备模型

模型体积较大（SFace 约 37 MB），不放进仓库，按 `pc/monitor_project/models/README.md` 里的链接下载到该目录。

### 2. 上位机

```powershell
cd pc
pip install -r requirements.txt
python monitor_project\main.py
```

界面里先录入人脸（写入本地 SQLite 人脸库），再用摄像头识别。识别命中后会在 `monitor_project/image/` 留抓拍图。

改 MQTT broker 地址：`pc/monitor_project/mqtt_door.py` 顶部的 `BROKER_HOST` / `BROKER_PORT`。

### 3. Broker（Windows）

```powershell
cd broker
.\start_broker.bat          # 用 mosquitto_door.conf 起一个 1883 明文监听
```

`configure_broker_admin.bat` / `setup_broker_as_admin.ps1` 用于把 mosquitto 注册成管理员方式启动的服务，可不跑。

### 4. 板端

```powershell
cd firmware\esp32_wifi_mqtt
copy main\wifi_credentials.h.example main\wifi_credentials.h   # 填入自己的 WiFi
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

> 仓库里没有 `sdkconfig`，第一次 build 会按默认配置生成；分区表用的是仓库内的 `partitions.csv`（app 4MB）。
> 如果之前用旧目录编译过，换目录后先 `idf.py fullclean`，否则 cmake 缓存还指向旧路径。

## MQTT 协议

| 主题 | 方向 | 载荷 | 说明 |
| --- | --- | --- | --- |
| `door/cmd` | PC → 板 | `{"cmd":"unlock","name":"张三","score":0.93,"ts":1731234567}` | 也支持纯文本 `unlock`、`{"cmd":"ping"}`、`{"cmd":"say"}` |
| `door/status` | 板 → PC | `{"status":"accepted","code":1,...}` | 收到命令后的执行回执 |
| `door/online` | 板 → PC | `online` / 遗嘱 `offline` | 上线通告与掉线遗嘱 |

PC 端为了避免同一个人站在镜头前被反复开锁，做了"在场锁定"：同一姓名 `REENTER_GAP_SECONDS = 3.0` 秒内不重复下发，离开画面超过该时间再回来才会重新触发。

## 硬件与踩坑要点

- 功放 NS4168 的 `SPK_EN` 不在 GPIO 上，要经 XL9555 的 IO 扩展拉高才出声；不拉高时 I2S 数据正常但喇叭静音。这一点是对照原理图定位出来的。
- 语音用 `EMBED_FILES` 把 16 kHz 单声道 PCM 编进固件（`DOOR_CTRL/unlock_voice.pcm`），所以 app 分区从默认 1MB 调到 4MB。
- `onenet_dm_init()` 与 `door_ctrl_init()` 都会配置 GPIO15 的 LEDC 通道，后配置的生效，初始化顺序不能反。
- 完整实测参数（PC/板端 IP、broker 地址、接线）见 `docs/ESP32门锁联动说明.md`。

## 未包含的内容

- 人脸库 `face_record.db`、抓拍图 `image/`、onnx 模型：含个人生物特征与体积问题，均已在 `.gitignore` 中排除。
- WiFi 账号密码：从源码抽到 `main/wifi_credentials.h`（示例见同目录 `.example`），不入库。
- 构建产物 `build/`、`managed_components/`、`sdkconfig` 以及本机的 `_build.bat` / `_flash.bat`（写死了本机 IDF 路径）。
