# -*- coding: utf-8 -*-
"""Day08 人脸识别系统 v0.2 —— 把 monitor.ui 和摄像头 / 人脸库接起来

运行：
    C:\\Users\\Hxj18\\AppData\\Local\\Programs\\Python\\Python311\\python.exe main.py

界面文件：../ui/monitor.ui（改完用 pyuic5 重新生成 ../ui/Ui_monitor.py，类名 monitor_Form）
人脸库  ：./face_record.db        表 face_record
截图目录：./image
检测模型：./models/face_detection_yunet_2023mar.onnx
识别模型：./models/face_recognition_sface_2021dec.onnx
"""

import os
import sys
import time

import cv2
import numpy as np
from PyQt5 import QtCore, QtGui, QtWidgets

BASE_DIR = os.path.dirname(os.path.abspath(__file__))          # monitor_project
DAY_DIR = os.path.dirname(BASE_DIR)                            # Day08
UI_DIR = os.path.join(DAY_DIR, "ui")
sys.path.insert(0, UI_DIR)

from Ui_monitor import monitor_Form   # noqa: E402  （ui 目录要先进 path）
import face_utils as fu               # noqa: E402


def log_event(message, tag="操作"):
    """统一格式打到终端：[11:23:45] [操作] xxx"""
    print("[%s] [%s] %s" % (time.strftime("%H:%M:%S"), tag, message), flush=True)


# ---------------------------------------------------------------- 摄像头线程
class CameraThread(QtCore.QThread):
    """取帧 + 识别都放在子线程里，主线程只负责画界面

    frame_signal : 已经画好框的 BGR 帧
    info_signal  : 一次识别的汇总结果（已节流，不会每帧都刷界面）
    error_signal : 摄像头出错（会关闭摄像头）
    notice_signal: 识别出错（只弹提示，摄像头继续跑）
    """

    frame_signal = QtCore.pyqtSignal(object)
    info_signal = QtCore.pyqtSignal(dict)
    error_signal = QtCore.pyqtSignal(str)
    notice_signal = QtCore.pyqtSignal(str)

    def __init__(self, camera_index=0, parent=None):
        """构造：保存镜头序号并建立与界面线程通信的信号（每帧一个 info）。"""
        super().__init__(parent)
        self.camera_index = camera_index
        self.recognizing = False            # 由界面的"开始/停止识别"控制
        self.threshold = fu.DEFAULT_THRESHOLD
        self.last_frame = None              # 已画框的帧：截图保存用
        self.last_raw_frame = None          # 原始帧：抓拍录入用（避免把框线存成特征）
        self._running = True
        self._last_key = None
        self._last_time = 0.0

    def stop(self):
        """请求退出线程：置停止标志，让 run() 里的循环尽快结束。"""
        self._running = False

    def run(self):
        """线程主循环：抓帧 -> face_utils 检测/比对 -> 用 info 信号把结果发给界面。"""
        cap = None
        try:
            cap = cv2.VideoCapture(self.camera_index)
            if not cap.isOpened():
                log_event("摄像头打开失败（索引 %d）" % self.camera_index, "错误")
                self.error_signal.emit("摄像头打开失败（可能被其它程序占用，或没有接摄像头）")
                return

            try:
                width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
                height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
            except Exception:                       # 个别驱动拿不到属性，不影响取帧
                width = height = 0
            log_event("摄像头已打开，索引 %d，分辨率 %dx%d" % (self.camera_index, width, height), "摄像头")

            while self._running:
                ok, frame = cap.read()
                if not ok:
                    log_event("摄像头读取失败，线程退出", "错误")
                    self.error_signal.emit("摄像头读取失败")
                    break

                # 注意：这里故意不做水平镜像。镜像后同一张脸的特征会和
                # 从图片录入的（未镜像）不一致，容易认成陌生人。
                raw = frame
                annotated = raw
                faces, results = [], []

                if self.recognizing:
                    try:
                        faces_info = fu.detect_faces_ex(raw, min_size=(60, 60))
                        faces = [item["rect"] for item in faces_info]
                        for item in faces_info:
                            results.append(fu.recognize(raw, rect=item["rect"], row=item["row"],
                                                        threshold=self.threshold))
                        annotated = fu.annotate_frame(raw.copy(), faces, results, self.threshold)
                    except Exception as exc:
                        log_event("识别出错：%s" % exc, "错误")
                        self.notice_signal.emit("识别出错：%s" % exc)
                        self.recognizing = False
                        faces, results = [], []
                        annotated = raw

                self.last_raw_frame = raw.copy()
                self.last_frame = annotated.copy()
                self.frame_signal.emit(annotated)
                self._emit_info(faces, results)
                self.msleep(5)
        except Exception as exc:
            # PyQt5 里子线程抛出未捕获异常会直接终止整个进程（0xC0000409），
            # 所以这里必须兜住，改成走信号弹提示。
            log_event("摄像头线程异常退出：%s" % exc, "错误")
            self.error_signal.emit("摄像头线程异常：%s" % exc)
        finally:
            if cap is not None:
                cap.release()
            log_event("摄像头线程结束", "摄像头")

    # ------------------------------------------------------------------
    def _emit_info(self, faces, results):
        """把一帧的检测/识别结果打包成 dict 发给界面（人脸数、是否命中、相似度等）。"""
        best_name, best_similarity = None, 0.0
        for name, similarity in results:
            if similarity >= best_similarity:
                best_name, best_similarity = name, similarity

        key = (self.recognizing, len(faces), best_name, round(best_similarity, 2))
        now = time.time()
        if key == self._last_key and now - self._last_time < 0.5:
            return
        self._last_key, self._last_time = key, now

        self.info_signal.emit({
            "recognizing": self.recognizing,
            "face_count": len(faces),
            "name": best_name,
            "similarity": best_similarity,
            "matched": best_name is not None and best_similarity >= self.threshold,
            "time": time.strftime("%H:%M:%S"),
        })


# ---------------------------------------------------------------- 主窗口
class MonitorWindow(QtWidgets.QWidget):
    def __init__(self):
        """界面初始化：加载 UI、初始化阈值与状态变量、绑定按钮、启动门锁 MQTT。"""
        super().__init__()
        self.ui = monitor_Form()
        self.ui.setupUi(self)
        self.setWindowTitle("人脸识别系统 v0.2")

        self.camera = None
        self.people_count = 0
        self.feature_count = 0
        self._latest_info = None
        self._last_verdict = None           # 上一次的识别结论，用来判断要不要打日志
        self._has_live_frame = False        # 是否已经收到过一帧画面（截图/抓拍要用）
        self.door = None                    # 门锁 MQTT 客户端（连不上就纯本地识别）

        fu.init_db()
        log_event("程序启动：数据库 %s" % fu.DB_PATH, "启动")
        log_event("截图目录 %s" % fu.IMAGE_DIR, "启动")
        log_event("检测模型 %s（%s）" % (
            os.path.basename(fu.YUNET_MODEL) if os.path.exists(fu.YUNET_MODEL) else "缺失",
            "YuNet" if os.path.exists(fu.YUNET_MODEL) else "Haar 回退"), "启动")
        log_event("识别模型 %s" % (
            os.path.basename(fu.SFACE_MODEL) if os.path.exists(fu.SFACE_MODEL) else "缺失，识别不可用"), "启动")

        # 两个展示框只读，避免被误输入
        self.ui.textEdit_2.setReadOnly(True)
        self.ui.textEdit3.setReadOnly(True)

        # 阈值默认 0.60
        self.ui.doubleSpinBox.setDecimals(2)
        self.ui.doubleSpinBox.setSingleStep(0.01)
        self.ui.doubleSpinBox.setValue(fu.DEFAULT_THRESHOLD)

        self._bind_buttons()
        self.refresh_face_list()
        self._update_button_states()        # 初始：只有「开启摄像头」等按钮可点
        self._init_door_mqtt()              # 门锁联动（连不上只告警，不影响识别）

        has_detect, has_recognize = fu.models_ready()
        if not has_recognize:
            self.ui.label_3.setText("缺少识别模型 %s，识别功能不可用" % os.path.basename(fu.SFACE_MODEL))
        elif not has_detect:
            self.ui.label_3.setText("缺少检测模型，请放到 %s" % fu.MODEL_DIR)

    # -------------------------------------------------- 门锁联动
    def _init_door_mqtt(self):
        """连接本地 mosquitto（PC 上跑的那个）。

        连不上只打印一行告警，识别功能照常可用；
        需要联动时先启动 mosquitto，再重开本程序即可。
        """
        try:
            from mqtt_door import DoorMqtt
        except Exception as exc:                       # noqa: BLE001
            log_event("门锁联动不可用（导入 mqtt_door 失败：%s）" % exc, "门锁")
            return

        try:
            client = DoorMqtt()
            self.door = client
            ok = client.connect(timeout=1.0)
            if ok:
                log_event("门锁 MQTT 已连接 %s:%d，识别成功会自动开锁"
                          % (client.host, client.port), "门锁")
            else:
                log_event("门锁 MQTT 未连接（mosquitto 没启动或 IP 不对），仅本地识别", "门锁")
        except Exception as exc:                       # noqa: BLE001
            self.door = None
            log_event("门锁 MQTT 初始化失败：%s" % exc, "门锁")

    # -------------------------------------------------- 按钮 → 槽函数 绑定
    def _bind_buttons(self):
        """按 objectName 绑定，不按按钮文字——以后改文案功能也不会断"""
        handlers = {
            "btn1": self.on_open_camera,        # 开启摄像头
            "btn2": self.on_close_camera,       # 关闭摄像头
            "btn3": self.on_start_recognize,    # 开始识别
            "btn4": self.on_stop_recognize,     # 停止识别
            "btn5": self.on_save_snapshot,      # 截图保存
            "btn6": self.on_add_from_image,     # 从图片录入
            "btn7": self.on_add_from_capture,   # 抓拍录入
            "btn8": self.on_delete_selected,    # 删除选中
            "btn9": self.on_refresh_list,       # 刷新列表
        }
        for name, handler in handlers.items():
            button = getattr(self.ui, name, None)
            if button is not None:
                button.clicked.connect(handler)
        self.ui.doubleSpinBox.valueChanged.connect(self.on_threshold_changed)

    def _update_button_states(self):
        """按当前状态决定哪些按钮能点，点了没反应比直接置灰更让人迷惑

        没开摄像头   ：只有「开启摄像头」「从图片录入」「删除」「刷新」能点
        摄像头预览中 ：关闭摄像头 / 开始识别 / 截图 / 抓拍录入 能点
        识别进行中   ：只能点「停止识别」，避免重复点开始
        """
        running = self.camera is not None and self.camera.isRunning()
        recognizing = running and bool(getattr(self.camera, "recognizing", False))
        has_frame = running and self._has_live_frame

        states = {
            "btn1": not running,                       # 开启摄像头
            "btn2": running,                           # 关闭摄像头
            "btn3": running and not recognizing,       # 开始识别
            "btn4": recognizing,                       # 停止识别
            "btn5": has_frame,                         # 截图保存
            "btn6": True,                              # 从图片录入（不需要摄像头）
            "btn7": has_frame,                         # 抓拍录入
            "btn8": True,                              # 删除选中
            "btn9": True,                              # 刷新列表
        }
        for name, enabled in states.items():
            button = getattr(self.ui, name, None)
            if button is not None and button.isEnabled() != enabled:
                button.setEnabled(enabled)

    # -------------------------------------------------- 识别控制区
    def on_open_camera(self):
        """“打开摄像头”：创建采集线程并启动，成功后刷新按钮启停状态。"""
        log_event("点击「开启摄像头」")
        if self.camera is not None and self.camera.isRunning():
            log_event("摄像头已经在运行，忽略这次点击", "提示")
            self._update_status(extra="摄像头已经在运行")
            return
        self.camera = CameraThread(0)
        self.camera.threshold = float(self.ui.doubleSpinBox.value())
        self.camera.frame_signal.connect(self.on_frame)
        self.camera.info_signal.connect(self.on_info)
        self.camera.error_signal.connect(self.on_camera_error)
        self.camera.notice_signal.connect(self.on_notice)
        self.camera.start()
        self._has_live_frame = False
        log_event("摄像头线程已启动，阈值 %.2f" % self.camera.threshold, "摄像头")
        self._update_button_states()
        self._update_status(extra="摄像头已开启")

    def on_close_camera(self):
        """“关闭摄像头”：停止采集线程、释放设备、清空画面占位。"""
        log_event("点击「关闭摄像头」")
        if self.camera is None:
            self._update_status(extra="摄像头未开启")
            self._update_button_states()
            return
        self.camera.stop()
        self.camera.wait(2000)
        self.camera = None
        self._has_live_frame = False
        log_event("摄像头已关闭", "摄像头")
        self.ui.label_video.clear()                 # 清空画面，黑底由样式表保持
        self.ui.textEdit_2.setPlainText("摄像头未开启")
        self.ui.label4.setText("")
        self._latest_info = None
        self._update_button_states()
        self._update_status()

    def on_start_recognize(self):
        """“开始识别”：打开识别开关，CameraThread 开始做特征比对。"""
        log_event("点击「开始识别」")
        if self.camera is None:
            log_event("还没开摄像头，拒绝开始识别", "提示")
            QtWidgets.QMessageBox.information(self, "提示", "请先开启摄像头")
            self._update_button_states()
            return
        self.camera.threshold = float(self.ui.doubleSpinBox.value())
        self.camera.recognizing = True
        log_event("开始识别，阈值 %.2f，人脸库 %d 人 %d 条特征" % (
            self.camera.threshold, self.people_count, self.feature_count), "识别")
        self._update_button_states()
        self._update_status()

    def on_stop_recognize(self):
        """“停止识别”：关掉识别开关，只显示画面不比对。"""
        log_event("点击「停止识别」")
        if self.camera is not None:
            self.camera.recognizing = False
        log_event("识别已停止", "识别")
        self._update_button_states()
        self._update_status(extra="识别已停止")

    def on_threshold_changed(self, value):
        """阈值滑条回调：更新识别阈值（默认 0.60），并往终端写一行日志。"""
        if self.camera is not None:
            self.camera.threshold = float(value)
        log_event("阈值调整为 %.2f" % float(value), "参数")

    def on_save_snapshot(self):
        """“截图保存”：把当前画面存到 monitor_project/image，文件名带时间戳。"""
        log_event("点击「截图保存」")
        frame = self.camera.last_frame if self.camera is not None else None
        if frame is None:
            log_event("还没有画面，截图取消", "提示")
            QtWidgets.QMessageBox.warning(self, "提示", "还没有画面，请先开启摄像头")
            return
        try:
            path = fu.save_snapshot(frame, prefix="snapshot")
        except Exception as exc:
            log_event("截图保存失败：%s" % exc, "错误")
            QtWidgets.QMessageBox.warning(self, "保存失败", str(exc))
            return
        log_event("截图已保存 %s" % path, "文件")
        self._update_status(extra="截图已保存：%s" % os.path.basename(path))
        QtWidgets.QMessageBox.information(self, "截图保存", "已保存到：\n%s" % path)

    # -------------------------------------------------- 人脸库管理
    def on_add_from_image(self):
        """“从图片录入”：选图 -> 检测最大人脸 -> 提特征 -> 入库（同名则覆盖）。"""
        log_event("点击「从图片录入」")
        start_dir = fu.IMAGE_DIR if os.path.isdir(fu.IMAGE_DIR) else BASE_DIR
        path, _ = QtWidgets.QFileDialog.getOpenFileName(
            self, "选择人脸图片", start_dir, "图片文件 (*.png *.jpg *.jpeg *.bmp)"
        )
        if not path:
            log_event("没有选择图片，录入取消", "提示")
            return
        log_event("选择图片 %s" % path, "文件")
        image = fu.imread_unicode(path)
        if image is None:
            log_event("图片读取失败 %s" % path, "错误")
            QtWidgets.QMessageBox.warning(self, "提示", "图片读取失败：\n%s" % path)
            return

        faces_info = fu.detect_faces_ex(image, min_size=(40, 40))
        log_event("图片检测到 %d 张人脸（%dx%d）" % (len(faces_info), image.shape[1], image.shape[0]), "检测")
        if not faces_info:
            QtWidgets.QMessageBox.warning(self, "提示", "这张图片里没有检测到人脸")
            return

        item = faces_info[0]            # 已按面积排序，取最大的一张
        name, ok = QtWidgets.QInputDialog.getText(self, "录入人脸", "请输入姓名：")
        if not ok:
            log_event("取消输入姓名，录入放弃", "提示")
            return
        name = (name or "").strip()
        if not name:
            log_event("姓名为空，录入放弃", "提示")
            QtWidgets.QMessageBox.warning(self, "提示", "姓名不能为空")
            return

        try:
            record_id = fu.save_face(name, image, rect=item["rect"], row=item["row"])
        except Exception as exc:
            log_event("录入失败：%s" % exc, "错误")
            QtWidgets.QMessageBox.warning(self, "录入失败", str(exc))
            return

        log_event("录入成功：%s（记录 id=%d，人脸框 %dx%d）" % (name, record_id, item["rect"][2], item["rect"][3]), "数据库")
        self.refresh_face_list()
        self._update_status(extra="已录入「%s」" % name)

    def on_add_from_capture(self):
        """“从画面录入”：用摄像头当前帧的人脸建档，需先开摄像头且检测到人脸。"""
        log_event("点击「抓拍录入」")
        frame = self.camera.last_raw_frame if self.camera is not None else None
        if frame is None:
            log_event("还没有画面，抓拍录入取消", "提示")
            QtWidgets.QMessageBox.warning(self, "提示", "还没有画面，请先开启摄像头")
            return

        faces_info = fu.detect_faces_ex(frame, min_size=(50, 50))
        log_event("当前帧检测到 %d 张人脸" % len(faces_info), "检测")
        if not faces_info:
            QtWidgets.QMessageBox.warning(self, "提示", "画面里没有检测到人脸，请正对摄像头")
            return

        item = faces_info[0]
        name, ok = QtWidgets.QInputDialog.getText(self, "抓拍录入", "请输入姓名：")
        if not ok:
            log_event("取消输入姓名，抓拍录入放弃", "提示")
            return
        name = (name or "").strip()
        if not name:
            log_event("姓名为空，抓拍录入放弃", "提示")
            QtWidgets.QMessageBox.warning(self, "提示", "姓名不能为空")
            return

        try:
            record_id = fu.save_face(name, frame, rect=item["rect"], row=item["row"])
        except Exception as exc:
            log_event("抓拍录入失败：%s" % exc, "错误")
            QtWidgets.QMessageBox.warning(self, "录入失败", str(exc))
            return

        log_event("抓拍录入成功：%s（记录 id=%d，人脸框 %dx%d）" % (name, record_id, item["rect"][2], item["rect"][3]), "数据库")
        self.refresh_face_list()
        self._update_status(extra="已抓拍录入「%s」" % name)

    def on_delete_selected(self):
        """“删除选中”：按人脸库列表里选中的姓名删除其全部特征。"""
        log_event("点击「删除选中」")
        cursor = self.ui.textEdit3.textCursor()
        text = cursor.selectedText().replace("\u2029", " ").strip()
        if not text:                                  # 没选中就取光标所在那一行
            text = cursor.block().text().strip()
        if not text:
            log_event("列表里没有选中任何人，删除取消", "提示")
            QtWidgets.QMessageBox.information(self, "提示", "请先在列表里选中要删除的人")
            return

        name = text.split("（")[0].strip()             # "老张（1 条特征）" -> "老张"
        if not name:
            log_event("没能从列表行里解析出姓名：%r" % text, "提示")
            return
        log_event("准备删除「%s」" % name, "数据库")

        answer = QtWidgets.QMessageBox.question(
            self, "删除确认", "确定删除「%s」的人脸特征吗？" % name,
            QtWidgets.QMessageBox.Yes | QtWidgets.QMessageBox.No,
            QtWidgets.QMessageBox.No,
        )
        if answer != QtWidgets.QMessageBox.Yes:
            log_event("用户取消删除「%s」" % name, "提示")
            return

        deleted = fu.delete_by_name(name)
        self.refresh_face_list()
        if deleted:
            log_event("已删除「%s」的 %d 条特征" % (name, deleted), "数据库")
            self._update_status(extra="已删除「%s」的 %d 条特征" % (name, deleted))
        else:
            log_event("库里没有「%s」，删除无效" % name, "提示")
            self._update_status(extra="库里没有「%s」" % name)

    def on_refresh_list(self):
        """“刷新”：重新从数据库读姓名，填到人脸库多行框。"""
        log_event("点击「刷新列表」")
        self.refresh_face_list()

    def refresh_face_list(self):
        """读库并刷新人脸库列表（一行一个姓名）。"""
        people = fu.list_people()
        self.people_count = len(people)
        self.feature_count = sum(count for _, count in people)
        lines = ["%s（%d 条特征）" % (name, count) for name, count in people]
        self.ui.textEdit3.setPlainText("\n".join(lines))
        log_event("人脸库：%d 人 %d 条特征 -> %s" % (
            self.people_count, self.feature_count, "、".join(lines) if lines else "空"), "数据库")
        self._update_status()

    # -------------------------------------------------- 画面与结果回写
    def on_frame(self, frame):
        """收到一帧画面：等比缩放后显示到界面。"""
        if frame is None:
            return
        if not self._has_live_frame:           # 第一帧到了，截图/抓拍录入才可用
            self._has_live_frame = True
            self._update_button_states()
        height, width = frame.shape[:2]
        rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
        image = QtGui.QImage(rgb.data, width, height, width * 3, QtGui.QImage.Format_RGB888)
        pixmap = QtGui.QPixmap.fromImage(image.copy())

        target = self.ui.label_video.size()
        if target.width() > 0 and target.height() > 0:
            pixmap = pixmap.scaled(target, QtCore.Qt.KeepAspectRatio, QtCore.Qt.SmoothTransformation)
        self.ui.label_video.setPixmap(pixmap)

    def on_info(self, info):
        """收到识别结果：更新姓名/相似度文本框与陌生人提示，命中时触发门锁 MQTT 发送。"""
        self._latest_info = info
        face_count = int(info.get("face_count", 0))
        recognizing = bool(info.get("recognizing"))
        stamp = info.get("time", time.strftime("%H:%M:%S"))

        if not recognizing:
            # 没在识别：画面里有没有脸都没意义，别写成"未检测到人脸"误导人
            result_text = "姓名：--\n相似度：-\n时间：%s" % stamp
            self.ui.label4.setText("")
        elif face_count == 0:
            result_text = "姓名：未检测到人脸\n相似度：-\n时间：%s" % stamp
            self.ui.label4.setText("")
        elif info.get("matched"):
            result_text = "姓名：%s\n相似度：%.2f\n时间：%s" % (
                info.get("name"), info.get("similarity", 0.0), stamp
            )
            self.ui.label4.setText(str(info.get("name")))
            # 识别命中 -> 发 MQTT 开锁命令（3 秒内同名只发一次，不会刷屏）
            if self.door is not None and self.door.publish_unlock(
                    str(info.get("name")), float(info.get("similarity", 0.0))):
                log_event("已发送开锁命令：%s（相似度 %.2f）"
                          % (info.get("name"), info.get("similarity", 0.0)), "门锁")
        else:
            result_text = "姓名：陌生人\n相似度：%.2f\n时间：%s" % (
                info.get("similarity", 0.0), stamp
            )
            self.ui.label4.setText("陌生人")

        verdict = (recognizing, face_count, bool(info.get("matched")), info.get("name"))
        if verdict != self._last_verdict:          # 只在识别结论变化时打一行，避免刷屏
            self._last_verdict = verdict
            if not recognizing:
                log_event("界面：未开始识别", "结果")
            elif face_count == 0:
                log_event("画面里没有检测到人脸", "结果")
            elif info.get("matched"):
                log_event("识别到「%s」，相似度 %.2f（阈值 %.2f）" % (
                    info.get("name"), info.get("similarity", 0.0),
                    self.camera.threshold if self.camera is not None else fu.DEFAULT_THRESHOLD), "结果")
            else:
                log_event("判为陌生人，最高相似度 %.2f（阈值 %.2f）" % (
                    info.get("similarity", 0.0),
                    self.camera.threshold if self.camera is not None else fu.DEFAULT_THRESHOLD), "结果")

        self.ui.textEdit_2.setPlainText(result_text)
        self._update_status(info=info)

    # -------------------------------------------------- 状态栏
    def _update_status(self, extra=None, info=None):
        """刷新底部状态栏文字。"""
        if info is None:
            info = self._latest_info or {}

        if self.camera is None:
            head, count = "摄像头未开启", 0
        elif info.get("recognizing"):
            head, count = "实时识别中", int(info.get("face_count", 0))
        else:
            head, count = "摄像头已开启|未开始识别", 0

        text = "%s|检测到%d张人脸|特征库:%d人%d条特征" % (
            head, count, self.people_count, self.feature_count
        )
        if extra:
            text += "|" + extra
        self.ui.label_3.setText(text)

    # -------------------------------------------------- 异常与退出
    def on_notice(self, message):
        """识别出错：只提示并停止识别，摄像头继续预览"""
        log_event("识别异常：%s" % message, "错误")
        if self.camera is not None:
            self.camera.recognizing = False
        QtWidgets.QMessageBox.warning(self, "识别异常", message)
        self._update_button_states()
        self._update_status(extra="识别已停止")

    def on_camera_error(self, message):
        """摄像头异常回调：提示错误并复位按钮状态。"""
        log_event("摄像头异常：%s" % message, "错误")
        QtWidgets.QMessageBox.warning(self, "摄像头异常", message)
        if self.camera is not None:
            self.camera.stop()
            self.camera.wait(1000)
            self.camera = None
        self._has_live_frame = False
        self.ui.label_video.clear()
        self._update_button_states()
        self._update_status(extra="摄像头已关闭")

    def closeEvent(self, event):
        """退出清理：停线程、关摄像头、断开 MQTT，避免后台残留。"""
        log_event("关闭窗口，清理摄像头线程", "退出")
        if self.camera is not None:
            self.camera.stop()
            self.camera.wait(2000)
        if self.door is not None:
            self.door.close()
            self.door = None
            log_event("门锁 MQTT 已断开", "退出")
        event.accept()


def main():
    """程序入口：创建 QApplication、实例化 monitor_Form、进入事件循环。"""
    app = QtWidgets.QApplication(sys.argv)
    window = MonitorWindow()
    window.show()
    sys.exit(app.exec_())


if __name__ == "__main__":
    main()
