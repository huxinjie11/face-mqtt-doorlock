# 模型说明

程序按 `monitor_project` 目录下的相对路径找模型，两个 onnx 文件体积较大（SFace 约 37 MB），没有放进仓库，需要自己下载到这里：

| 文件 | 用途 | 下载 |
| --- | --- | --- |
| `face_detection_yunet_2023mar.onnx` | YuNet 人脸检测（约 230 KB） | https://github.com/opencv/opencv_zoo/raw/main/models/face_detection_yunet/face_detection_yunet_2023mar.onnx |
| `face_recognition_sface_2021dec.onnx` | SFace 人脸特征比对（约 37 MB） | https://github.com/opencv/opencv_zoo/raw/main/models/face_recognition_sface/face_recognition_sface_2021dec.onnx |

PowerShell 一行下载：

```powershell
curl.exe -L -o face_detection_yunet_2023mar.onnx https://github.com/opencv/opencv_zoo/raw/main/models/face_detection_yunet/face_detection_yunet_2023mar.onnx
curl.exe -L -o face_recognition_sface_2021dec.onnx https://github.com/opencv/opencv_zoo/raw/main/models/face_recognition_sface/face_recognition_sface_2021dec.onnx
```

Haar 级联文件 `haarcascade_frontalface_default.xml` 由 OpenCV 自带（`cv2.data.haarcascades`），不需要单独下载；YuNet 模型缺失时程序会回退到 Haar 检测。

模型来源：OpenCV Zoo（Apache-2.0）。
