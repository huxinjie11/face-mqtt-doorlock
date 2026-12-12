# ESP32-S3 门锁联动（需求 ②：识别 → MQTT → 灯亮 + 语音"开锁成功"）

> 舵机按你的要求先不做，但接口已经留好（`door_lock_motion()` 空函数），之后补一处即可。

## 〇、当前实测已通过的配置（2026-11-16）

| 项 | 值 |
|---|---|
| PC WiFi | SSID `TP-LINK_XXXX`，IP **192.168.111.122**（网线那张 `192.168.10.18` 与板子不在同一网段，别用） |
| 板端 WiFi | `TP-LINK_XXXX`，实测拿到 **192.168.111.109** |
| 板端 broker 地址 | `components/DOOR_MQTT/door_mqtt.h` → `mqtt://192.168.111.122:1883` |
| PC 端 broker 地址 | `monitor_project/mqtt_door.py` → `BROKER_HOST = "192.168.111.122"` |
| broker 运行方式 | 用户态实例 `broker\start_broker.bat`（0.0.0.0:1883，防火墙已放行） |
| 实测结果 | 板子上电播报正常；`door/online` = online；发 `door/cmd` 后板子回 `{"event":"accepted","ok":true}` |

> 开机自检开关：`main/esp32_wifi_mqtt.c` 的 `DOOR_SELFTEST_ON_BOOT`，演示完改成 `0`，否则每次上电都会响一声。

### 播报节流（方案 B：在场锁定）

位置：`monitor_project/mqtt_door.py` 顶部 `REENTER_GAP_SECONDS = 3.0`

| 场景 | 行为 |
|---|---|
| 人识别成功，一直站在镜头前 | **只播报 1 次**（不再每 3 秒重复） |
| 人离开画面超过 3 秒，再回来 | 重新播报 1 次 |
| 换了另一个已录入的人 | 各自独立，各自播报 |
| `mqtt_door.py unlock` 手动命令 | `force=True`，不受限制 |

原理：识别程序 20fps，每帧都会调 `publish_unlock()`，函数里记「每个人最后一次被看到的时间」——还在场就只刷新时间不发命令，超过 3 秒没被看到就视为离开。所以 `main.py` 一行都不用改。
想让"离开多久算离开"更宽松，就调大 `REENTER_GAP_SECONDS`（例如 5.0）。


## 一、现在能跑成什么样

PC 上的人脸识别程序认出「xin」→`paho-mqtt` 发 `door/cmd` → 局域网 `mosquitto` → ESP32-S3 → 蓝灯亮起 + 喇叭播报"开锁成功" → 回执 `door/status`。

语音**没有买任何模块**：你板上的 `NS4168` I2S 功放 + 板载喇叭已经在用（依据 `CX-ESP32S3原理图.pdf`）。

## 二、改了哪些文件

### ESP32 工程 `Day08\Esp32_Mqtt\esp32_wifi_mqtt\`

| 文件 | 状态 | 作用 |
|---|---|---|
| `components/BSP/AUDIO/nocodec_audio.c/.h` | 新增（自 xiaozhi 移植） | I2S 喇叭 `init_speaker()` / `audio_write()` |
| `components/BSP/I2C/i2c.c/.h` | 新增 | I2C_NUM_1（SCL=IO11/SDA=IO10） |
| `components/BSP/XL9555/xl9555.c/.h` | 新增（裁剪版） | 只为写 `SPK_EN`（功放使能） |
| `components/BSP/CMakeLists.txt` | 修改 | 加入上面三个目录 + `esp_driver_i2c` `esp_driver_i2s` |
| `components/DOOR_CTRL/door_ctrl.c/.h` | **新增** | 蓝灯 + 语音 + 开锁流程任务 |
| `components/DOOR_CTRL/unlock_voice.pcm` | **新增** | 16kHz/16bit/mono 裸 PCM，35920 字节 ≈ 1.12 秒 |
| `components/DOOR_CTRL/CMakeLists.txt` | 新增 | `EMBED_FILES` 把 PCM 烧进 flash |
| `components/DOOR_MQTT/door_mqtt.c/.h` | **新增** | 连本地 mosquitto，订阅 `door/cmd`，上报 `door/status` |
| `components/DOOR_MQTT/CMakeLists.txt` | 新增 | 依赖 `mqtt`(esp-mqtt) + `json`(cJSON) |
| `main/esp32_wifi_mqtt.c` | 修改 | 加 `door_ctrl_init()`、`door_mqtt_start()`、开机自检 |
| `partitions.csv` + `sdkconfig` | 新增/修改 | app 分区 1MB → **4MB**（原来只剩 2% 空间） |
| `_build.bat` / `_flash.bat` | 新增 | 免配环境的编译/烧录脚本 |
| OneNET 相关代码 | **未改动** | 云端那条链路原样保留，两条链路互不影响 |

### PC 工程 `Day08\monitor_project\`

| 文件 | 状态 | 作用 |
|---|---|---|
| `mqtt_door.py` | **新增** | `DoorMqtt` 类：连接、发布开锁、3 秒同名去重、监听回执 |
| `main.py` | 修改（3 处小改） | ① `__init__` 创建门锁客户端 ② 识别命中时发命令 ③ 关窗时断开 |

`main.py` 里新增的逻辑只有一个方法 `_init_door_mqtt()` + `on_info()` 里 4 行发送代码，**识别逻辑一行没动**。

### 其他

| 文件 | 作用 |
|---|---|
| `Day08\broker\setup_broker_as_admin.ps1` | 一次性提权脚本：改 mosquitto 配置 + 重启服务 + 放行 1883 |

## 三、原理图核对结果（硬件依据）

| 器件 | 引脚 | 说明 |
|---|---|---|
| U5 NS4168（3W I2S 功放） | CTRL=**SPK_EN**，LRCLK=**IO9**，BCLK=**IO46**，SDATA=**IO8** | `SPK_EN` 经 R14 5.1K **下拉**，必须由 XL9555 拉高 |
| XL9555（I2C 0x20） | P0_0 = `SPK_EN`，SCL=**IO11**，SDA=**IO10** | 功放不使能 = 完全静音且无任何报错（最大的坑） |
| 蓝色 LED2 | **IO15** → R17 1K → Q3(SS8050) → LED | **高电平点亮**（NPN） |
| WS2812 ×2 | **IO18** DIN | 现有代码在用，本次没动 |
| 喇叭 | VOP/VON 经 C17 100uF | 板载 8Ω 喇叭 |

## 四、三步跑通

### 第 1 步：让 broker 允许局域网访问（需要一次管理员权限）

现在 mosquitto 只监听 `127.0.0.1`，板子是连不上的。两种做法，任选：

**A. 右键运行脚本（推荐）**
`Day08\broker\setup_broker_as_admin.ps1` → 右键「使用 PowerShell 运行」，UAC 点「是」。

**B. 手动三条命令（管理员 PowerShell）**
```powershell
# 1) 改配置：在 C:\Program Files\mosquitto\mosquitto.conf 追加两行
listener 1883 0.0.0.0
allow_anonymous true
# 2) 重启服务
Restart-Service mosquitto
# 3) 放行端口
netsh advfirewall firewall add rule name="mosquitto-door-1883" dir=in action=allow protocol=TCP localport=1883 profile=any
```

验证：`Get-NetTCPConnection -LocalPort 1883 -State Listen` 里应出现 `0.0.0.0` 或本机 IP，不再是只有 `127.0.0.1`。

### 第 2 步：确认板子和 PC 在同一网段

板端 WiFi 还是 `main/esp32_wifi_mqtt.c` 里写死的 `FAST_2#3AE / 1234512345`。
**PC 要连同一个网络**，否则板子永远连不上 broker。

查 PC 的 IPv4（当前这台是 `192.168.10.18`）：
```powershell
ipconfig
```

如果 PC 连的不是 `FAST_2#3AE` 那个热点，就改板端这行，或者把 PC 也连上去（推荐后者，省得烧两次）。

### 第 3 步：改 IP → 编译 → 烧录 → 听声音

**两处 IP 必须一致**：

1. `components/DOOR_MQTT/door_mqtt.h` 第 15 行 `DOOR_BROKER_URI`
2. `monitor_project/mqtt_door.py` 的 `BROKER_HOST`

```bat
:: 编译
Day08\Esp32_Mqtt\esp32_wifi_mqtt\_build.bat

:: 烧录 + 串口监视（COM 号看设备管理器）
Day08\Esp32_Mqtt\esp32_wifi_mqtt\_flash.bat COM3
```

上电后串口会打印：

```
I (xxx) DOOR: 蓝灯就绪 (GPIO15, LEDC ch1)
I (xxx) xl9555: ready (addr 0x20), SPK_EN 已配置为输出且默认关闭
I (xxx) DOOR: 功放使能 SPK_EN=1, 等待上电稳定
I (xxx) audio: speaker ready: bclk=46 ws=9 dout=8 @16000Hz
I (xxx) MAIN: 开机自检: 触发一次开锁动作(灯亮+语音)
I (xxx) DOOR: ======== 开锁流程开始 ========
I (xxx) DOOR: [语音] 开始播报
```

**听到"开锁成功"就说明需求 ② 的硬件链路通了。**

> 开机自检开关：`main/esp32_wifi_mqtt.c` 的 `DOOR_SELFTEST_ON_BOOT`，验证完改成 `0`，否则每次上电都会响一声。

## 五、验证 MQTT 联动

板子连上 broker 后串口会出现：

```
I (xxx) DOOR_MQTT: 已连上 broker: mqtt://192.168.10.18:1883
I (xxx) DOOR_MQTT: 已订阅 door/cmd (QoS1)
```

**方式一：命令行手动触发**（不用摄像头）

```powershell
# 用 mosquitto 自带客户端
& "C:\Program Files\mosquitto\mosquitto_pub.exe" -h 192.168.10.18 -t door/cmd -m unlock

# 或走 PC 端封装（带回执日志）
cd pc\monitor_project
python mqtt_door.py unlock
```

板子应该灯亮 + 播报，PC 端会收到 `door/status {"event":"accepted","ok":true...}`。

**方式二：跑识别程序**

```powershell
cd pc\monitor_project
python main.py
```

终端会多出两行：

```
[hh:mm:ss] [门锁] 门锁 MQTT 已连接 192.168.10.18:1883，识别成功会自动开锁
[hh:mm:ss] [门锁] 已发送开锁命令：xin（相似度 0.83）
```

对着摄像头识别成功后，板子自动开锁。

## 六、排错表

| 现象 | 原因 | 处理 |
|---|---|---|
| 灯亮但**完全没声音** | `SPK_EN` 没打开（或 XL9555 未初始化） | 看串口有没有 `功放使能 SPK_EN=1`；有就查喇叭排线 |
| 声音是**乱码/快进** | PCM 采样率和 I2S 不一致 | 本工程固定 16000Hz，重新生成 PCM 时也必须是 16k |
| 板子一直 `TCP 层错误` 重连 | broker 还在只听 127.0.0.1 / 防火墙 / 不同网段 | 先做第 1 步，再查 `ipconfig` 网段 |
| PC 端日志 `门锁 MQTT 未连接` | mosquitto 没启动或 IP 不对 | `Get-Service mosquitto`，改 `mqtt_door.py` 的 IP |
| 开锁一次响好几遍 | PC 端去重被绕过 | `mqtt_door.py` 的 `DEDUPE_SECONDS=3.0`，别把 `force=True` 用在识别回调里 |
| 播报瞬间灯闪一下 | 3W 功放开机冲击 | 已加 120ms 上电延时；若仍闪，把延时加到 200ms |

## 七、想换播报内容（比如"开锁成功，欢迎回家"）

```powershell
# 1) 用系统中文 TTS 合成（Huihui 音色）
$v = New-Object -ComObject SAPI.SpVoice
$v.Speak("开锁成功，欢迎回家", 1)   # 1 = 存成文件

# 2) 转成 16kHz / 16bit / 单声道裸 PCM，覆盖 components/DOOR_CTRL/unlock_voice.pcm
#    （用 python + numpy 重采样，或者 GoldWave/Audacity 导出 raw PCM）
```

改完重新 `_build.bat` 即可，文件名不能变。

## 八、下一步（舵机，你说之后再加）

`door_ctrl.c` 里已经留好：

```c
static void door_lock_motion(void)
{
    /* TODO(舵机) */
}
```

加舵机时只需要在这里补 LEDC（建议 `GPIO42`，原 PDM 麦克风数据脚，本项目不用）：50Hz / 13bit，2.5% ≈ 0°，7.5% ≈ 中位，12.5% ≈ 180°；动作做完把占空比清零，避免堵转。**上层 MQTT 逻辑一行都不用改。**
