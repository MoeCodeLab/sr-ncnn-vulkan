"""同步视频超分示例（init -> setModelPath -> initSet -> upscale_video -> stop）。
Synchronous video super-resolution demo (init -> setModelPath -> initSet -> upscale_video -> stop).
"""

from pathlib import Path
import time
from sr_vulkan import VideoTaskController, sr_vulkan as sr, upscale_video

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"
MODELS_DIR = SCRIPT_DIR.parent / "models"

# 修改为本机 ffmpeg 路径与测试视频路径 / Set local ffmpeg path and sample video path
FFMPEG_PATH = "ffmpeg"
INPUT_VIDEO = SCRIPT_DIR / "0.mp4"
OUTPUT_VIDEO = OUTPUT_DIR / "video_sr.mp4"


def main():
    if not INPUT_VIDEO.is_file():
        raise FileNotFoundError(f"Input video not found: {INPUT_VIDEO}")
    OUTPUT_DIR.mkdir(exist_ok=True)

    try:
        # 1. 初始化引擎并设置模型目录 / Initialize engine and set models directory
        status = sr.init()
        gpu_infos = sr.getGpuInfo()
        if MODELS_DIR.is_dir():
            sr.setModelPath(str(MODELS_DIR))

        # 2. 选择设备（无可用 Vulkan GPU 时自动回退 CPU）
        # 2. Select device (auto-fallback to CPU without Vulkan GPU)
        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and "LLVM" in gpu_infos[0])
        status = sr.initSet(-1, sr.getCpuCoreNum()) if use_cpu else sr.initSet(0)
        model_index = sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X
        if status != 0:
            raise RuntimeError(f"initSet failed: {sr.getLastError()}")
        print(f"Device: {'CPU' if use_cpu else gpu_infos[0]} | model: {sr.getModelName(model_index)}")

        # 3. 同步流式超分视频（自动识别 8-bit / 10-bit 与色彩元数据，无损拷贝音轨与字幕）
        #    可通过 VideoTaskController 在其他线程安全调用 pause()/resume()/cancel()
        # 3. Upscale video synchronously (auto-detects 8-bit / 10-bit & color metadata, copies audio/subtitles)
        #    Use VideoTaskController to pause()/resume()/cancel() safely from another (e.g. GUI) thread.
        controller = VideoTaskController()

        def on_status(ev):
            stage = ev["stage"]
            if stage == "running":
                total_str = str(ev["totalFrames"]) if ev["totalFrames"] > 0 else "?"
                eta_str = f"{ev['eta']:.1f}s" if ev["eta"] is not None else "--"
                print(
                    f"\r[{stage}] {ev['frames']}/{total_str} ({ev['percent']:.1f}%) "
                    f"| {ev['fps']:.2f} fps | ETA {eta_str}",
                    end="",
                    flush=True,
                )
            else:
                print(f"\n[{stage}] frames={ev['frames']}/{ev['totalFrames']}")
            return True

        res = upscale_video(
            ffmpeg_path=FFMPEG_PATH,
            input_path=INPUT_VIDEO,
            output_path=OUTPUT_VIDEO,
            model_index=model_index,
            scale=2.0,
            bit_depth="auto",
            crf=18,
            controller=controller,
            status_callback=on_status,
            callback_interval=0.1,
        )
        print(
            f"\nSaved: {res['outputPath']} | "
            f"{res['inWidth']}x{res['inHeight']} -> {res['outWidth']}x{res['outHeight']} | "
            f"{res['inBitDepth']}bit -> {res['outPixFmt']} ({res['vcodec']}) | "
            f"frames: {res['frames']} | cost: {res['tick']:.2f}s ({res['avgFps']:.2f} fps)"
        )
    finally:
        sr.stop()
        time.sleep(1)


if __name__ == "__main__":
    main()
