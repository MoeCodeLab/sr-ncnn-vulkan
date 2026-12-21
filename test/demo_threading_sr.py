"""多线程异步批量超分示例（并发提交任务 + 后台线程接收结果）。
Multi-threaded async batch super-resolution demo (submit tasks + background result receivers).
"""

from pathlib import Path
import queue
import threading
import time
from sr_vulkan import sr_vulkan as sr

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"
MODELS_DIR = SCRIPT_DIR.parent / "models"


def receive_images(tasks, done_queue, task_names):
    """后台循环读取完成结果并保存。 / Background worker that fetches and saves finished results."""
    while tasks.get() is not None:
        res = sr.load2(0)
        if res is None:
            break
        back_id = res["backId"]
        if not res["data"]:
            print(f"SR failed: backId={back_id}, error={res['error']}", flush=True)
        else:
            out_path = OUTPUT_DIR / f"{task_names[back_id]}.{res['format']}"
            out_path.write_bytes(res["data"])
            print(
                f"Saved: {out_path} | "
                f"{res['inWidth']}x{res['inHeight']} -> {res['outWidth']}x{res['outHeight']} | "
                f"{res['bitDepth']}bit | cost: {res['tick']:.3f}s",
                flush=True,
            )
        done_queue.put(back_id)


def main():
    data = (SCRIPT_DIR / "0.jpg").read_bytes()
    OUTPUT_DIR.mkdir(exist_ok=True)

    tasks = queue.Queue()
    done_queue = queue.Queue()
    task_names = {}
    receivers = []
    pending = 0

    try:
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        if MODELS_DIR.is_dir():
            sr.setModelPath(str(MODELS_DIR))

        # 配置解码 / 推理 / 编码线程数（须在 initSet 之前调用）
        # Configure decode / proc / encode thread counts (must be called before initSet)
        sr.setThreadNum(2, 2, 2)

        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and "LLVM" in gpu_infos[0])
        status = sr.initSet(-1, sr.getCpuCoreNum()) if use_cpu else sr.initSet(0)
        if status != 0:
            raise RuntimeError(f"initSet failed: {sr.getLastError()}")
        print(f"Device: {'CPU' if use_cpu else gpu_infos[0]}", flush=True)

        # 启动结果接收线程 / Start background receiver threads
        for i in range(2):
            t = threading.Thread(target=receive_images, args=(tasks, done_queue, task_names), name=f"sr-loader-{i}")
            t.start()
            receivers.append(t)

        # 批量提交任务（不指定 format 时保持原格式）
        # Enqueue batch tasks (empty format keeps original image format)
        jobs = [
            ("MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X", ""),
            ("MODEL_WAIFU2X_ANIME_UP2X_DENOISE3X", "webp"),
            ("MODEL_REALCUGAN_PRO_UP2X_DENOISE3X", "jxl"),
        ]
        for back_id, (model_name, fmt) in enumerate(jobs, 1):
            model_index = getattr(sr, model_name)
            task_names[back_id] = f"tmp_{model_name}_{back_id}"
            if sr.add(data, model_index, back_id, scale=2.0, format=fmt) <= 0:
                raise RuntimeError(f"add task failed: {sr.getLastError()}")
            tasks.put(back_id)
            pending += 1
            print(f"Submitted: backId={back_id}, model={model_name}", flush=True)
    finally:
        for _ in range(pending):
            done_queue.get()
        for _ in receivers:
            tasks.put(None)
        sr.stop()
        for t in receivers:
            t.join(timeout=5)
        time.sleep(1)


if __name__ == "__main__":
    main()
