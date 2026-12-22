"""自定义模型注册与超分示例（registerModel + process）。
Custom ncnn model registration and super-resolution demo (registerModel + process).

注意 / Notes:
- 模型目录下需包含 <modelName>.param 和 <modelName>.bin 文件。
  The model directory must contain <modelName>.param and <modelName>.bin.
- 默认使用 realesrgan 引擎，也支持指定 engine="waifu2x" / "realcugan" / "realsr"（均支持 Vulkan GPU 与 CPU）。
  Default engine is "realesrgan"; also supports "waifu2x" / "realcugan" / "realsr" (all support Vulkan GPU and CPU).
"""

from pathlib import Path
import time
from sr_vulkan import sr_vulkan as sr

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"
MODELS_DIR = SCRIPT_DIR.parent / "models"

# 要注册的自定义模型（对应 models/apisr/2x_APISR_RRDB_GAN_generator.{param,bin}）
# Custom model to register (maps to models/apisr/2x_APISR_RRDB_GAN_generator.{param,bin})
MODEL_DIR = "apisr"
MODEL_NAME = "2x_APISR_RRDB_GAN_generator"
MODEL_SCALE = 2


def main():
    data = (SCRIPT_DIR / "0.jpg").read_bytes()
    OUTPUT_DIR.mkdir(exist_ok=True)

    try:
        # 1. 初始化并选择设备（无可用 Vulkan GPU 时自动回退 CPU）
        # 1. Initialize and select device (auto-fallback to CPU if no Vulkan GPU is available)
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        sr.setModelPath(str(MODELS_DIR))

        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and "LLVM" in gpu_infos[0])
        status = sr.initSet(-1, sr.getCpuCoreNum()) if use_cpu else sr.initSet(0)
        if status != 0:
            raise RuntimeError(f"initSet failed: {sr.getLastError()}")
        print(f"Device: {'CPU' if use_cpu else gpu_infos[0]}")

        # 2. 注册自定义模型（返回标准模式索引，TTA 模式索引为 model_index + 1）
        # 2. Register custom model (returns standard index; TTA index is model_index + 1)
        model_index = sr.registerModel(MODEL_NAME, MODEL_DIR, scale=MODEL_SCALE)
        if model_index < 0:
            raise RuntimeError(f"registerModel failed: {sr.getLastError()}")

        # 3. 同步超分并保存结果 / Run synchronous SR and save result
        res = sr.process(data, model_index, scale=float(MODEL_SCALE), format="png")
        if not res or not res["data"]:
            raise RuntimeError(f"process failed: {res['error'] if res else sr.getLastError()}")

        out_path = OUTPUT_DIR / f"custom_{MODEL_NAME}.{res['format']}"
        out_path.write_bytes(res["data"])
        print(
            f"Saved: {out_path} | "
            f"{res['inWidth']}x{res['inHeight']} -> {res['outWidth']}x{res['outHeight']} | "
            f"{res['bitDepth']}bit | cost: {res['tick']:.3f}s"
        )
    finally:
        sr.stop()
        time.sleep(1)


if __name__ == "__main__":
    main()
