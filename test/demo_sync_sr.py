"""同步单图超分示例（init -> initSet -> process -> stop）。
Synchronous single-image super-resolution demo (init -> initSet -> process -> stop).
"""

from pathlib import Path
import time
from sr_vulkan import sr_vulkan as sr

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"
MODELS_DIR = SCRIPT_DIR.parent / "models"


def main():
    data = (SCRIPT_DIR / "0.jpg").read_bytes()
    OUTPUT_DIR.mkdir(exist_ok=True)

    try:
        # 1. 初始化引擎并设置模型目录（未设置时默认使用包内目录）
        # 1. Initialize engine and set models directory (defaults to package dir if unset)
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        if MODELS_DIR.is_dir():
            sr.setModelPath(str(MODELS_DIR))

        # 2. 选择设备（无可用 Vulkan GPU 时自动回退 CPU）
        # 2. Select compute device (auto-fallback to CPU if no Vulkan GPU is available)
        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and "LLVM" in gpu_infos[0])
        status = sr.initSet(-1, sr.getCpuCoreNum()) if use_cpu else sr.initSet(0)
        if status != 0:
            raise RuntimeError(f"initSet failed: {sr.getLastError()}")
        print(f"Device: {'CPU' if use_cpu else gpu_infos[0]}")

        # 3. 同步超分（按倍率放大；也可传 width/height 指定精确目标分辨率）
        # 3. Run synchronous SR (by scale ratio, or pass width/height for exact output size)
        model_index = sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X
        res = sr.process(data, model_index, scale=2.0)
        if not res or not res["data"]:
            raise RuntimeError(f"process failed: {res['error'] if res else sr.getLastError()}")

        out_path = OUTPUT_DIR / f"sync.{res['format']}"
        out_path.write_bytes(res["data"])
        print(
            f"Saved: {out_path} | "
            f"{res['inWidth']}x{res['inHeight']} -> {res['outWidth']}x{res['outHeight']} | "
            f"{res['bitDepth']}bit | cost: {res['tick']:.3f}s"
        )
    finally:
        # stop() 为异步释放资源，留出短暂退出时间
        # stop() shuts down worker threads asynchronously; allow brief cleanup time
        sr.stop()
        time.sleep(1)


if __name__ == "__main__":
    main()
