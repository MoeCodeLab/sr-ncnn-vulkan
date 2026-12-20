"""自定义模型注册与超分示例（registerModel）。

注意：
- 模型目录下需包含 <modelName>.param 和 <modelName>.bin 文件。
- 默认使用 realesrgan 引擎（仅支持 Vulkan GPU）；也支持指定 engine="waifu2x" / "realcugan" / "realsr"。
"""

from pathlib import Path
import time
from sr_vulkan import sr_vulkan as sr

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"
MODELS_DIR = SCRIPT_DIR.parent / "models"

# 要注册的自定义模型（对应 models/apisr/2x_APISR_RRDB_GAN_generator.{param,bin}）
MODEL_DIR = "apisr"
MODEL_NAME = "2x_APISR_RRDB_GAN_generator"
MODEL_SCALE = 2


def main():
    data = (SCRIPT_DIR / "0.jpg").read_bytes()
    OUTPUT_DIR.mkdir(exist_ok=True)

    try:
        # 1. 初始化并启用 GPU 0
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        if status < 0 or not gpu_infos:
            raise RuntimeError(f"自定义 RealESRGAN 模型需要可用 Vulkan GPU：{gpu_infos}")

        sr.setModelPath(str(MODELS_DIR))
        if sr.initSet(0) != 0:
            raise RuntimeError(f"initSet 失败：{sr.getLastError()}")
        print(f"当前设备：{gpu_infos[0]}")

        # 2. 注册自定义模型（返回标准模式索引，TTA 模式索引为 model_index + 1）
        model_index = sr.registerModel(MODEL_NAME, MODEL_DIR, scale=MODEL_SCALE)
        if model_index < 0:
            raise RuntimeError(f"registerModel 失败：{sr.getLastError()}")

        # 3. 提交超分任务并读取结果
        if sr.add(data, model_index, backId=1, scale=float(MODEL_SCALE), format="png") <= 0:
            raise RuntimeError(f"add 失败：{sr.getLastError()}")

        res = sr.load2(0)
        if not res or not res["data"]:
            raise RuntimeError(f"超分失败：{res['error'] if res else sr.getLastError()}")

        out_path = OUTPUT_DIR / f"custom_{MODEL_NAME}.{res['format']}"
        out_path.write_bytes(res["data"])
        print(
            f"已保存：{out_path} | "
            f"{res['inWidth']}x{res['inHeight']} -> {res['outWidth']}x{res['outHeight']} | "
            f"耗时：{res['tick']:.3f}s"
        )
    finally:
        sr.stop()
        time.sleep(1)


if __name__ == "__main__":
    main()
