"""内置模型超分耗时对比示例。"""

import math
from pathlib import Path
import queue
import threading
import time
from sr_vulkan import sr_vulkan as sr
from sr_vulkan import enum

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"
MODELS_DIR = SCRIPT_DIR.parent / "models"
BASE_MODEL = "MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X"


def receive_images(tasks, results, task_names):
    """读取完成结果并记录耗时。"""
    while tasks.get() is not None:
        res = sr.load2(0)
        if res is None:
            break
        back_id = res["backId"]
        if not res["data"]:
            print(f"超分失败：backId={back_id}, error={res['error']}", flush=True)
            results.put((back_id, None, res["error"]))
            continue

        out_path = OUTPUT_DIR / f"{task_names[back_id]}.{res['format']}"
        out_path.write_bytes(res["data"])
        print(f"已完成：{task_names[back_id]} | 耗时：{res['tick']:.3f}s", flush=True)
        results.put((back_id, res, ""))


def main():
    data = (SCRIPT_DIR / "0.jpg").read_bytes()
    OUTPUT_DIR.mkdir(exist_ok=True)

    # 遍历所有内置模型（如需跳过 TTA 模型可过滤：not m.endswith("_TTA")）
    model_names = list(enum.AllModelNames)

    tasks = queue.Queue()
    results = queue.Queue()
    task_names = {}
    model_by_id = {}
    receiver = None
    pending = 0

    try:
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        if MODELS_DIR.is_dir():
            sr.setModelPath(str(MODELS_DIR))

        sr.setThreadNum(1, 1, 1)
        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and "LLVM" in gpu_infos[0])
        status = sr.initSet(-1, sr.getCpuCoreNum()) if use_cpu else sr.initSet(0)
        if status != 0:
            raise RuntimeError(f"initSet 失败：{sr.getLastError()}")
        print(f"当前设备：{'CPU' if use_cpu else gpu_infos[0]}，待测模型数：{len(model_names)}", flush=True)

        receiver = threading.Thread(target=receive_images, args=(tasks, results, task_names), name="sr-loader")
        receiver.start()

        for back_id, model_name in enumerate(model_names, 1):
            model_index = getattr(sr, model_name)
            model_by_id[back_id] = model_name
            task_names[back_id] = f"tmp_{model_name}_{back_id}"
            if sr.add(data, model_index, back_id, scale=2.0) <= 0:
                raise RuntimeError(f"提交 {model_name} 失败：{sr.getLastError()}")
            tasks.put(back_id)
            pending += 1
    finally:
        succeeded = []
        failed = []
        base_cost = 0.0

        for _ in range(pending):
            back_id, res, err = results.get()
            name = model_by_id[back_id]
            if res is None:
                failed.append((name, err))
            else:
                succeeded.append((name, res["tick"], res["procTick"]))
                if name == BASE_MODEL:
                    base_cost = max(0.0001, res["tick"])

        if receiver is not None:
            tasks.put(None)

        if succeeded:
            succeeded.sort(key=lambda item: item[1])
            base_cost = base_cost or max(0.0001, succeeded[0][1])
            print("\n=== 耗时排名 ===", flush=True)
            for rank, (name, tick, proc_tick) in enumerate(succeeded, 1):
                rate = math.trunc(tick / base_cost * 100)
                print(f"排名：{rank:2d}，模型：{name}，基准：{rate:4d}%，总耗时：{tick:.3f}s（推理：{proc_tick:.3f}s）")

        if failed:
            print("\n=== 失败模型 ===", flush=True)
            for name, err in failed:
                print(f"模型：{name}，错误：{err}")

        sr.stop()
        if receiver is not None:
            receiver.join(timeout=5)
        time.sleep(1)


if __name__ == "__main__":
    main()
