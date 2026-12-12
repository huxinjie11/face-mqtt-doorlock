# -*- coding: utf-8 -*-
"""人脸库与识别工具（SFace 版）

数据库 : monitor_project/face_record.db
数据表 : face_record(id, name, feature, create_time)
检测   : YuNet（models/face_detection_yunet_2023mar.onnx），失败时回退 Haar
识别   : SFace（models/face_recognition_sface_2021dec.onnx），余弦相似度 0~1

为什么不用 LBPH：
    LBPH 的距离是"卡方距离"，同一人实测就有 60~75，不同人 99~125，
    区分度很窄，换算成 0~1 后同一人也只有 0.3 左右，0.60 阈值永远判"陌生人"。
    SFace 输出的是余弦相似度：同一人实测 0.83，不同人 -0.03，0.60 阈值刚好可用。

对外接口（main.py 只认这些）：
    init_db()                              建库建表
    detect_faces_ex(image, min_size)       [{"rect": (x,y,w,h), "row": 人脸5点}, ...]
    detect_faces(image, min_size)          [(x, y, w, h), ...]
    save_face(name, image, rect, row)      录入一张人脸
    list_people()                          [(姓名, 特征条数), ...]
    delete_by_name(name)                   删除某个人
    recognize(image, rect, row)            (姓名 or None, 相似度 0~1)
    annotate_frame(frame, faces, results, threshold)   画框 + 写中文
    save_snapshot(frame, prefix)           保存截图到 image 目录
"""

import os
import sqlite3
import threading
import time

import cv2
import numpy as np

# ---------------------------------------------------------------- 路径与常量
BASE_DIR = os.path.dirname(os.path.abspath(__file__))
IMAGE_DIR = os.path.join(BASE_DIR, "image")          # 截图保存目录
MODEL_DIR = os.path.join(BASE_DIR, "models")         # 模型目录
DB_PATH = os.path.join(BASE_DIR, "face_record.db")

CASCADE_FILE = "haarcascade_frontalface_default.xml"
YUNET_MODEL = os.path.join(MODEL_DIR, "face_detection_yunet_2023mar.onnx")
SFACE_MODEL = os.path.join(MODEL_DIR, "face_recognition_sface_2021dec.onnx")

ALIGN_SIZE = (112, 112)         # SFace 的对齐尺寸
DEFAULT_THRESHOLD = 0.60        # 相似度阈值（余弦，0~1）
FEATURE_MAGIC = b"SFC1"         # 库里新特征的标记，用来和旧版 PNG 裁剪区分
LOG_VERBOSE = True              # 终端打印：补偿命中等诊断信息


def _log(message, tag="模块"):
    """统一日志出口：LOG_VERBOSE 打开时才打印，格式 [tag] message。"""
    if LOG_VERBOSE:
        print("[%s] [%s] %s" % (time.strftime("%H:%M:%S"), tag, message), flush=True)


def models_ready():
    """(有没有检测模型, 有没有识别模型)"""
    return (os.path.exists(YUNET_MODEL) or _cascade_path() is not None,
            os.path.exists(SFACE_MODEL))


# ---------------------------------------------------------------- 输入规整
def _as_bgr(image):
    """把各种输入统一成连续内存的 8 位 BGR 三通道，避免各类 cv2 报错"""
    if image is None:
        raise ValueError("图像为空")
    array = np.ascontiguousarray(image)
    if array.size == 0:
        raise ValueError("图像尺寸为 0")
    if array.dtype != np.uint8:
        array = cv2.normalize(array, None, 0, 255, cv2.NORM_MINMAX).astype(np.uint8)
    if array.ndim == 2:
        array = cv2.cvtColor(array, cv2.COLOR_GRAY2BGR)
    elif array.ndim == 3:
        channels = array.shape[2]
        if channels == 4:
            array = cv2.cvtColor(array, cv2.COLOR_BGRA2BGR)
        elif channels == 1:
            array = cv2.cvtColor(array, cv2.COLOR_GRAY2BGR)
        elif channels != 3:
            raise ValueError("不支持的通道数：%d" % channels)
    else:
        raise ValueError("不支持的图像维度：%d" % array.ndim)
    return array


# ---------------------------------------------------------------- 人脸检测
_detector = None
_detect_lock = threading.Lock()
_cascade = None


def _cascade_path():
    """定位 haarcascade 模型文件路径（老方案备用检测器）。"""
    candidates = [os.path.join(MODEL_DIR, CASCADE_FILE)]
    data_dir = getattr(getattr(cv2, "data", None), "haarcascades", "")
    if data_dir:
        candidates.append(os.path.join(data_dir, CASCADE_FILE))
    for path in candidates:
        if os.path.exists(path):
            return path
    return None


def get_detector():
    """懒加载 YuNet 检测器：首次调用读模型，之后复用同一实例。"""
    global _detector
    if _detector is None and os.path.exists(YUNET_MODEL):
        _detector = cv2.FaceDetectorYN.create(YUNET_MODEL, "", (320, 320), 0.6, 0.3, 5000)
        _log("YuNet 检测模型已加载 %s" % os.path.basename(YUNET_MODEL), "模型")
    return _detector


def get_cascade():
    """懒加载 Haar 级联检测器（备用方案，正常流程走 YuNet）。"""
    global _cascade
    if _cascade is None:
        path = _cascade_path()
        if not path:
            return None
        _cascade = cv2.CascadeClassifier(path)
        if _cascade.empty():
            _cascade = None
    return _cascade


def detect_faces_ex(image, min_size=(40, 40)):
    """返回 [{"rect": (x, y, w, h), "row": 15 维数组(含 5 个关键点) or None}, ...]"""
    bgr = _as_bgr(image)
    height, width = bgr.shape[:2]
    result = []

    detector = get_detector()
    if detector is not None:
        with _detect_lock:
            detector.setInputSize((width, height))
            _, rows = detector.detect(bgr)
        if rows is not None:
            for row in rows:
                x, y, w, h = (int(round(float(v))) for v in row[:4])
                x = max(x, 0)
                y = max(y, 0)
                w = min(w, width - x)
                h = min(h, height - y)
                if w < min_size[0] or h < min_size[1]:
                    continue
                result.append({"rect": (x, y, w, h), "row": row.copy()})
        result.sort(key=lambda d: d["rect"][2] * d["rect"][3], reverse=True)
        return result

    # 没有 YuNet 时回退 Haar（只有框、没有关键点，对齐会差一些）
    cascade = get_cascade()
    if cascade is None:
        return result
    gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
    for rect in cascade.detectMultiScale(gray, scaleFactor=1.1, minNeighbors=5, minSize=min_size):
        x, y, w, h = (int(v) for v in rect)
        result.append({"rect": (x, y, w, h), "row": None})
    result.sort(key=lambda d: d["rect"][2] * d["rect"][3], reverse=True)
    return result


def detect_faces(image, min_size=(60, 60)):
    """只要框，返回 [(x, y, w, h), ...]，按面积从大到小"""
    return [item["rect"] for item in detect_faces_ex(image, min_size)]


# ---------------------------------------------------------------- SFace 特征
_recognizer = None
_feature_lock = threading.Lock()


def get_recognizer():
    """懒加载 SFace 识别器：输出 128 维人脸特征。"""
    global _recognizer
    if _recognizer is None and os.path.exists(SFACE_MODEL):
        _recognizer = cv2.FaceRecognizerSF.create(SFACE_MODEL, "")
        _log("SFace 识别模型已加载 %s" % os.path.basename(SFACE_MODEL), "模型")
    return _recognizer


def _align_by_rect(bgr, rect):
    """没有关键点时，按框裁剪（稍微外扩）再缩放"""
    x, y, w, h = rect
    pad_x, pad_y = int(w * 0.08), int(h * 0.08)
    x0 = max(x - pad_x, 0)
    y0 = max(y - pad_y, 0)
    x1 = min(x + w + pad_x, bgr.shape[1])
    y1 = min(y + h + pad_y, bgr.shape[0])
    crop = bgr[y0:y1, x0:x1]
    if crop.size == 0:
        return None
    return cv2.resize(crop, ALIGN_SIZE, interpolation=cv2.INTER_AREA)


def feature_from(image, rect=None, row=None):
    """算 SFace 128 维特征；有关键点时用 alignCrop，对齐更准"""
    recognizer = get_recognizer()
    if recognizer is None:
        return None
    bgr = _as_bgr(image)
    if row is not None:
        aligned = recognizer.alignCrop(bgr, row)
    elif rect is not None:
        aligned = _align_by_rect(bgr, rect)
    else:
        return None
    if aligned is None:
        return None
    return recognizer.feature(aligned).reshape(-1).astype(np.float32)


# ---------------------------------------------------------------- 数据库
def ensure_dirs():
    """确保截图目录存在，截图前调用。"""
    for path in (IMAGE_DIR, MODEL_DIR):
        os.makedirs(path, exist_ok=True)


def connect():
    """建立 SQLite 连接（允许跨线程使用，供界面线程直接复用一个连接）。"""
    ensure_dirs()
    return sqlite3.connect(DB_PATH)


def init_db():
    """建表 face_record(id, name, feature, create_time)，已存在则跳过。"""
    conn = connect()
    try:
        conn.execute(
            """CREATE TABLE IF NOT EXISTS face_record (
                   id INTEGER PRIMARY KEY AUTOINCREMENT,
                   name TEXT NOT NULL,
                   feature BLOB NOT NULL,
                   create_time TEXT NOT NULL
               )"""
        )
        conn.commit()
    finally:
        conn.close()


def _pack_feature(vector):
    """把 numpy 特征打包成入库 BLOB：前缀 b'SFC1' + 128 个 float32。"""
    return FEATURE_MAGIC + np.asarray(vector, dtype=np.float32).tobytes()


def _unpack_feature(blob):
    """新特征直接取；旧版 100x100 灰度 PNG 裁剪就地转 SFace（不改数据库内容）"""
    if blob[:4] == FEATURE_MAGIC:
        return np.frombuffer(blob[4:], dtype=np.float32).copy()

    image = cv2.imdecode(np.frombuffer(blob, dtype=np.uint8), cv2.IMREAD_GRAYSCALE)
    recognizer = get_recognizer()
    if image is None or recognizer is None:
        return None
    bgr = cv2.cvtColor(cv2.resize(image, ALIGN_SIZE, interpolation=cv2.INTER_CUBIC),
                       cv2.COLOR_GRAY2BGR)
    return recognizer.feature(bgr).reshape(-1).astype(np.float32)


def save_face(name, image, rect=None, row=None):
    """录入一张人脸，返回记录 id"""
    name = (name or "").strip()
    if not name:
        raise ValueError("姓名不能为空")
    if get_recognizer() is None:
        raise RuntimeError("缺少识别模型 %s" % os.path.basename(SFACE_MODEL))

    vector = feature_from(image, rect=rect, row=row)
    if vector is None:
        raise RuntimeError("没能从这张图里提取人脸特征")

    conn = connect()
    try:
        cur = conn.execute(
            "INSERT INTO face_record (name, feature, create_time) VALUES (?, ?, ?)",
            (name, _pack_feature(vector), time.strftime("%Y-%m-%d %H:%M:%S")),
        )
        conn.commit()
        record_id = cur.lastrowid
    finally:
        conn.close()

    invalidate_cache()
    return record_id


def list_records():
    """返回全部记录（id/name/create_time），供界面展示与删除定位。"""
    conn = connect()
    try:
        rows = conn.execute("SELECT id, name, create_time FROM face_record ORDER BY id").fetchall()
    finally:
        conn.close()
    return rows


def list_people():
    """返回去重后的姓名列表（人脸库管理多行框用）。"""
    conn = connect()
    try:
        rows = conn.execute(
            "SELECT name, COUNT(*) FROM face_record GROUP BY name ORDER BY MIN(id)"
        ).fetchall()
    finally:
        conn.close()
    return [(row[0], int(row[1])) for row in rows]


def count_people():
    """统计库里有几个人（按姓名去重）。"""
    conn = connect()
    try:
        return int(conn.execute("SELECT COUNT(DISTINCT name) FROM face_record").fetchone()[0])
    finally:
        conn.close()


def count_features():
    """统计库里一共有多少条特征模板。"""
    conn = connect()
    try:
        return int(conn.execute("SELECT COUNT(*) FROM face_record").fetchone()[0])
    finally:
        conn.close()


def delete_by_name(name):
    """按姓名删除其全部特征记录，并让特征缓存失效。"""
    conn = connect()
    try:
        cur = conn.execute("DELETE FROM face_record WHERE name = ?", (name,))
        conn.commit()
        deleted = cur.rowcount
    finally:
        conn.close()
    invalidate_cache()
    return deleted


def delete_by_id(record_id):
    """按记录 id 删除单条特征，并让特征缓存失效。"""
    conn = connect()
    try:
        cur = conn.execute("DELETE FROM face_record WHERE id = ?", (record_id,))
        conn.commit()
        deleted = cur.rowcount
    finally:
        conn.close()
    invalidate_cache()
    return deleted


# ---------------------------------------------------------------- 特征缓存与比对
_cache = []                 # [(record_id, name, 已归一化的特征)]
_cache_dirty = True
_cache_lock = threading.Lock()


def invalidate_cache():
    """清空内存特征缓存（增删人脸后必须调用，否则比对还用旧数据）。"""
    global _cache_dirty
    with _cache_lock:
        _cache_dirty = True
    with _comp_lock:                 # 特征库变了，之前的补偿结果也作废
        _comp_cache.clear()


def _refresh_cache():
    """从数据库重新加载全部特征到内存缓存（解码 BLOB 后统一做比对）。"""
    global _cache, _cache_dirty
    conn = connect()
    try:
        rows = conn.execute("SELECT id, name, feature FROM face_record ORDER BY id").fetchall()
    finally:
        conn.close()

    items = []
    for record_id, name, blob in rows:
        vector = _unpack_feature(blob)
        if vector is None:
            continue
        norm = float(np.linalg.norm(vector))
        if norm <= 0:
            continue
        items.append((int(record_id), name, vector / norm))     # 归一化后余弦＝点积
    _cache = items
    _cache_dirty = False


def _match_vector(vector):
    """把一张人脸的特征和整个特征库比一遍，返回 (姓名 or None, 相似度 0~1)"""
    global _cache

    if vector is None:
        return None, 0.0
    norm = float(np.linalg.norm(vector))
    if norm <= 0:
        return None, 0.0
    vector = vector / norm

    with _cache_lock:
        if _cache_dirty:
            _refresh_cache()
        items = list(_cache)

    if not items:
        return None, 0.0

    best_name, best_score = None, -1.0
    for _, name, stored in items:
        score = float(np.dot(stored, vector))
        if score > best_score:
            best_name, best_score = name, score

    return best_name, max(0.0, min(1.0, best_score))


# ---------------------------------------------------------------- 歪头补偿
ANGLE_STEPS = (25, -25, 45, -45)     # 依次尝试，命中就停
COMPENSATE_THROTTLE = 0.35           # 同一张脸 0.35 秒内不重复补偿，避免卡帧
_comp_cache = {}
_comp_lock = threading.Lock()
_comp_log = [0.0, None]           # [上次打印时间, 上次补偿角度]，避免刷屏


def _rotate_expand(image, angle):
    """围绕中心旋转并扩大画布，保证人脸不被切掉"""
    height, width = image.shape[:2]
    matrix = cv2.getRotationMatrix2D((width / 2.0, height / 2.0), angle, 1.0)
    cos, sin = abs(matrix[0, 0]), abs(matrix[0, 1])
    new_w, new_h = int(height * sin + width * cos), int(height * cos + width * sin)
    matrix[0, 2] += new_w / 2.0 - width / 2.0
    matrix[1, 2] += new_h / 2.0 - height / 2.0
    return cv2.warpAffine(image, matrix, (new_w, new_h),
                          flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)


def _face_crop(image, rect, pad_ratio=0.55):
    """裁出人脸周围一小块，补偿只在局部做，比转整帧快"""
    x, y, w, h = rect
    pad = int(max(w, h) * pad_ratio)
    crop = image[max(y - pad, 0):y + h + pad, max(x - pad, 0):x + w + pad]
    if crop.size == 0 or crop.shape[0] < 40 or crop.shape[1] < 40:
        return None
    return crop


def _closest_face(items, width, height):
    """旋转后块内可能检出多张，取最靠近块中心的那个（就是原来那张脸）"""
    if not items:
        return None
    cx, cy = width / 2.0, height / 2.0
    return min(items, key=lambda d: (d["rect"][0] + d["rect"][2] / 2.0 - cx) ** 2 +
                                     (d["rect"][1] + d["rect"][3] / 2.0 - cy) ** 2)


def recognize(image, rect=None, row=None, threshold=None, compensate=True, angles=ANGLE_STEPS):
    """返回 (姓名 or None, 相似度 0~1)

    threshold 给了就启用歪头补偿：第一次比对没过线、而且检测出来是关键点齐全的人脸时，
    在人脸周围裁块、按 ±25° / ±45° 转过来重新检测比对，取最高余弦。
    只在"没过线"时才多花时间，正面正常识别的速度和原来完全一样。
    """
    recognizer = get_recognizer()
    if recognizer is None:
        return None, 0.0

    image = _as_bgr(image)
    base_name, base_similarity = _match_vector(feature_from(image, rect=rect, row=row))
    best_name, best_similarity = base_name, base_similarity

    if (not compensate) or threshold is None or best_similarity >= threshold or rect is None:
        return best_name, best_similarity

    key = (int(rect[0]) // 40, int(rect[1]) // 40, int(rect[2]) // 40, int(rect[3]) // 40)
    now = time.time()
    with _comp_lock:
        cached = _comp_cache.get(key)
        if cached is not None and now - cached[0] < COMPENSATE_THROTTLE:
            return cached[1], cached[2]

    best_angle = 0
    for angle in angles:
        crop = _face_crop(image, rect)
        if crop is None:
            break
        rotated = _rotate_expand(crop, angle)
        item = _closest_face(detect_faces_ex(rotated, min_size=(30, 30)),
                             rotated.shape[1], rotated.shape[0])
        if item is None:
            continue
        candidate_name, candidate_similarity = _match_vector(
            feature_from(rotated, rect=item["rect"], row=item["row"]))
        if candidate_similarity > best_similarity:
            best_name, best_similarity, best_angle = candidate_name, candidate_similarity, angle
        if best_similarity >= threshold:       # 已经够线了，不用再转别的角度
            break

    # 只在"补偿真的救回来"时打一行，并且 2 秒内不重复（歪着头时别刷屏）
    if best_angle and best_similarity > base_similarity:
        if now - _comp_log[0] > 2.0 or _comp_log[1] != best_angle:
            _log("歪头补偿 %+d°：%.2f -> %.2f（%s）" % (
                best_angle, base_similarity, best_similarity, best_name), "补偿")
            _comp_log[0], _comp_log[1] = now, best_angle

    with _comp_lock:
        _comp_cache[key] = (now, best_name, best_similarity)
        if len(_comp_cache) > 64:              # 别让它无限增长
            for stale in sorted(_comp_cache, key=lambda k: _comp_cache[k][0])[:32]:
                _comp_cache.pop(stale, None)

    return best_name, best_similarity


# ---------------------------------------------------------------- 画框与中文
_font_cache = {}


def _cn_font(size=24):
    """返回绘制中文用的字体对象（按字号缓存，避免反复建字体）。"""
    if size in _font_cache:
        return _font_cache[size]
    font = None
    try:
        from PIL import ImageFont

        for path in ("C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/simhei.ttf"):
            if os.path.exists(path):
                font = ImageFont.truetype(path, size)
                break
    except Exception:
        font = None
    _font_cache[size] = font
    return font


def _draw_texts(frame, texts):
    """在画面上逐条绘字（OpenCV 不支持中文，这里用 PIL 转绘）。"""
    if not texts:
        return frame
    font = _cn_font(24)
    if font is None:
        for text, org, color in texts:
            cv2.putText(frame, text, org, cv2.FONT_HERSHEY_SIMPLEX, 0.8, color, 2, cv2.LINE_AA)
        return frame

    from PIL import Image, ImageDraw

    image = Image.fromarray(cv2.cvtColor(frame, cv2.COLOR_BGR2RGB))
    draw = ImageDraw.Draw(image)
    for text, org, color in texts:
        draw.text((org[0], org[1]), text, font=font, fill=(color[2], color[1], color[0]))
    return cv2.cvtColor(np.array(image), cv2.COLOR_RGB2BGR)


def annotate_frame(frame, faces, results, threshold=DEFAULT_THRESHOLD):
    """认识的绿框+姓名(相似度)，不认识的红框+陌生人"""
    texts = []
    for rect, (name, similarity) in zip(faces, results):
        x, y, w, h = rect
        matched = name is not None and similarity >= threshold
        color = (0, 255, 0) if matched else (0, 0, 255)
        cv2.rectangle(frame, (x, y), (x + w, y + h), color, 2)
        label = "%s (%.2f)" % (name, similarity) if matched else "陌生人"
        texts.append((label, (x, max(y - 32, 4)), color))
    return _draw_texts(frame, texts)


# ---------------------------------------------------------------- 文件读写
def imread_unicode(path, flags=cv2.IMREAD_COLOR):
    """支持中文路径的图片读取（cv2.imread 遇到非 ASCII 路径会返回 None）。"""
    try:
        data = np.fromfile(path, dtype=np.uint8)
        if data.size == 0:
            return None
        return cv2.imdecode(data, flags)
    except Exception:
        return None


def save_snapshot(frame, prefix="snapshot"):
    """保存画面到 image 目录：文件名 = 前缀 + 时间戳，返回完整路径。"""
    if frame is None:
        raise ValueError("没有可保存的画面")
    ensure_dirs()
    filename = "%s_%s.jpg" % (prefix, time.strftime("%Y%m%d_%H%M%S"))
    path = os.path.join(IMAGE_DIR, filename)
    ok, buf = cv2.imencode(".jpg", frame)
    if not ok:
        raise RuntimeError("图片编码失败")
    buf.tofile(path)
    return path
