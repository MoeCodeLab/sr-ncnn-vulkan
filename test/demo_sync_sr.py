"""同步单图超分示例（init -> initSet -> add -> load2 -> stop）。"""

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
        # 1. 初始化引擎并设置模型目录（未设置时默认使用 pip 安装的模型包）
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        if MODELS_DIR.is_dir():
            sr.setModelPath(str(MODELS_DIR))

        # 2. 选择设备（无可用 Vulkan GPU 时自动回退 CPU）
        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and "LLVM" in gpu_infos[0])
        status = sr.initSet(-1, sr.getCpuCoreNum()) if use_cpu else sr.initSet(0)
        if status != 0:
            raise RuntimeError(f"initSet 失败：{sr.getLastError()}")
        print(f"当前设备：{'CPU' if use_cpu else gpu_infos[0]}")

        # 3. 提交超分任务（按倍率放大；也可传 width/height 指定目标分辨率）
        model_index = sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X
        if sr.add(data, model_index, backId=1, scale=2.0) <= 0:
            raise RuntimeError(f"add 失败：{sr.getLastError()}")

        # 4. 阻塞等待结果并保存
        res = sr.load2(0)
        if not res or not res["data"]:
            raise RuntimeError(f"超分失败：{res['error'] if res else sr.getLastError()}")

        out_path = OUTPUT_DIR / f"sync_{res['backId']}.{res['format']}"
        out_path.write_bytes(res["data"])
        print(
            f"已保存：{out_path} | "
            f"{res['inWidth']}x{res['inHeight']} -> {res['outWidth']}x{res['outHeight']} | "
            f"耗时：{res['tick']:.3f}s"
        )
    finally:
        # stop() 为异步释放资源，留出短暂退出时间
        sr.stop()
        time.sleep(1)


if __name__ == "__main__":
    main()
